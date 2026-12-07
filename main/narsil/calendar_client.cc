#include "narsil/calendar_client.h"

#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <memory>
#include <mutex>
#include <utility>

#include "board.h"
#include "narsil/belly_console.h"
#include "narsil/narsil_network.h"
#include "settings.h"

#define TAG "Calendar"

namespace calendar_tab {

namespace {

using calendar_feeds::Calendar;
using calendar_feeds::kMaxCalendars;

constexpr const char* kSettingsNamespace = "calendar";
constexpr int kHttpId = 7;
constexpr int kHttpTimeoutMs = 15000;
// A calendar holds its whole history; past this it is not one the belly should read.
constexpr size_t kMaxFeedBytes = 16 * 1024 * 1024;
constexpr size_t kReadChunk = 2048;
constexpr TickType_t kVisiblePoll = pdMS_TO_TICKS(30 * 60 * 1000);
constexpr TickType_t kShowRefreshGap = pdMS_TO_TICKS(5 * 60 * 1000);
constexpr TickType_t kMinRefreshGap = pdMS_TO_TICKS(60 * 1000);
constexpr uint32_t kClientStack = 12 * 1024;

struct Download {
    bool ok = false;
    std::string error;
    std::vector<ical::Event> events;
};

std::mutex mutex;
std::array<Calendar, kMaxCalendars> calendars;
Snapshot snapshot;
// Bumped when the calendars change, so a download made with the old ones is dropped.
uint32_t generation = 0;
int wanted_year = 0;
int wanted_month = 0;
bool refresh_wanted = false;
bool screen_visible = false;
TickType_t last_fetch = 0;
TaskHandle_t task = nullptr;

std::string Key(const char* field, int slot) { return field + std::to_string(slot); }

void Wake() {
    if (task != nullptr) {
        xTaskNotifyGive(task);
    }
}

bool AnyCalendarLocked() {
    return std::any_of(calendars.begin(), calendars.end(),
                       [](const Calendar& calendar) { return !calendar.url.empty(); });
}

std::vector<Source> SourcesLocked() {
    std::vector<Source> sources(kMaxCalendars);
    for (int i = 0; i < kMaxCalendars; i++) {
        sources[i].name = calendars[i].name;
        sources[i].color = calendars[i].color;
    }
    return sources;
}

// After the calendars changed: forget what was downloaded and download it again.
void ResetLocked() {
    generation++;
    uint32_t version = snapshot.version;
    snapshot = Snapshot{};
    snapshot.calendars = SourcesLocked();
    snapshot.phase = AnyCalendarLocked() ? Phase::kIdle : Phase::kNoCalendars;
    snapshot.version = version + 1;
    refresh_wanted = true;
}

Download Fail(std::string error) {
    Download download;
    download.error = std::move(error);
    return download;
}

// Downloads one calendar and keeps its events of [from, to). The address is a secret,
// so it never appears in an error or a log.
Download Fetch(const std::string& url, int64_t from, int64_t to) {
    auto network = Board::GetInstance().GetNetwork();
    auto http = network ? network->CreateHttp(kHttpId) : nullptr;
    if (!http) {
        return Fail("Sin red.");
    }
    http->SetTimeout(kHttpTimeoutMs);
    http->SetHeader("User-Agent", "anduril-belly");
    http->SetHeader("Accept", "text/calendar");
    if (auto opened = http->Open("GET", url); !opened) {
        return Fail("No pude conectar con el calendario.");
    }
    auto status = http->GetStatusCode();
    if (!status) {
        http->Close();
        return Fail("El calendario no respondió.");
    }
    if (*status != 200) {
        http->Close();
        char message[64];
        std::snprintf(message, sizeof(message), "El calendario respondió con el error %d.",
                      static_cast<int>(*status));
        return Fail(message);
    }
    ical::Reader reader(from, to, kLocalOffsetMinutes);
    std::unique_ptr<char[]> buffer(new char[kReadChunk]);
    size_t total = 0;
    while (true) {
        auto read = http->Read(buffer.get(), kReadChunk);
        if (!read) {
            http->Close();
            return Fail("Se cortó la descarga del calendario.");
        }
        if (*read <= 0) {
            break;
        }
        total += static_cast<size_t>(*read);
        if (total > kMaxFeedBytes) {
            http->Close();
            return Fail("El calendario es demasiado grande.");
        }
        reader.Feed(buffer.get(), static_cast<size_t>(*read));
    }
    http->Close();
    ical::Result result = reader.Finish();
    if (!result.ok) {
        return Fail("La dirección no es un calendario.");
    }
    Download download;
    download.ok = true;
    download.events = std::move(result.events);
    return download;
}

void ClientTask(void*) {
    NarsilWaitForNetwork();
    while (true) {
        TickType_t wait;
        {
            std::lock_guard<std::mutex> lock(mutex);
            wait = screen_visible ? kVisiblePoll : portMAX_DELAY;
        }
        bool timed_out = ulTaskNotifyTake(pdTRUE, wait) == 0;

        int year = 0;
        int month = 0;
        uint32_t fetch_generation = 0;
        std::array<Calendar, kMaxCalendars> fetch_calendars;
        {
            std::lock_guard<std::mutex> lock(mutex);
            bool stale = wanted_year != snapshot.year || wanted_month != snapshot.month;
            bool due = refresh_wanted || stale || (timed_out && screen_visible);
            refresh_wanted = false;
            if (!due || wanted_year == 0 || !AnyCalendarLocked()) {
                continue;
            }
            year = wanted_year;
            month = wanted_month;
            fetch_generation = generation;
            fetch_calendars = calendars;
            snapshot.phase = Phase::kLoading;
            snapshot.version++;
            last_fetch = xTaskGetTickCount();
        }

        int64_t from = 0;
        int64_t to = 0;
        calendar_feeds::MonthWindow(year, month, &from, &to);
        std::vector<Source> sources(kMaxCalendars);
        std::vector<Entry> events;
        for (int i = 0; i < kMaxCalendars; i++) {
            sources[i].name = fetch_calendars[i].name;
            sources[i].color = fetch_calendars[i].color;
            if (fetch_calendars[i].url.empty()) {
                continue;
            }
            Download download = Fetch(fetch_calendars[i].url, from, to);
            sources[i].loaded = download.ok;
            sources[i].error = download.error;
            if (!download.ok) {
                ESP_LOGW(TAG, "Calendar %d: %s", i + 1, download.error.c_str());
            }
            for (auto& event : download.events) {
                events.push_back(Entry{std::move(event), i});
            }
        }
        std::stable_sort(events.begin(), events.end(), [](const Entry& a, const Entry& b) {
            return a.event.start < b.event.start;
        });
        ESP_LOGI(TAG, "%04d-%02d: %u events", year, month, static_cast<unsigned>(events.size()));

        std::lock_guard<std::mutex> lock(mutex);
        if (fetch_generation != generation) {
            continue;
        }
        snapshot.phase = Phase::kReady;
        snapshot.year = year;
        snapshot.month = month;
        snapshot.from = from;
        snapshot.to = to;
        snapshot.calendars = std::move(sources);
        snapshot.events = std::move(events);
        snapshot.version++;
    }
}

void Store(int slot, const Calendar* calendar) {
    {
        Settings settings(kSettingsNamespace, true);
        if (calendar != nullptr) {
            settings.SetString(Key("name", slot), calendar->name);
            settings.SetInt(Key("color", slot), static_cast<int32_t>(calendar->color));
            settings.SetString(Key("url", slot), calendar->url);
        } else {
            settings.EraseKey(Key("name", slot));
            settings.EraseKey(Key("color", slot));
            settings.EraseKey(Key("url", slot));
        }
    }
    {
        std::lock_guard<std::mutex> lock(mutex);
        calendars[slot - 1] = calendar != nullptr ? *calendar : Calendar{};
        ResetLocked();
    }
    Wake();
}

bool HandleConsoleLine(const std::string& line) {
    calendar_feeds::Command command = calendar_feeds::ParseCommand(line);
    switch (command.kind) {
        case calendar_feeds::CommandKind::kNone:
            return false;
        case calendar_feeds::CommandKind::kQuery: {
            std::array<Calendar, kMaxCalendars> listed;
            {
                std::lock_guard<std::mutex> lock(mutex);
                listed = calendars;
            }
            for (int i = 0; i < kMaxCalendars; i++) {
                if (listed[i].url.empty()) {
                    std::printf("calendar %d empty\n", i + 1);
                } else {
                    std::printf("calendar %d #%06X %s\n", i + 1,
                                static_cast<unsigned>(listed[i].color), listed[i].name.c_str());
                }
            }
            return true;
        }
        case calendar_feeds::CommandKind::kErase:
            Store(command.slot, nullptr);
            std::printf("calendar %d erased\n", command.slot);
            return true;
        case calendar_feeds::CommandKind::kSet:
            Store(command.slot, &command.calendar);
            std::printf("calendar %d saved\n", command.slot);
            return true;
        case calendar_feeds::CommandKind::kInvalid:
            std::printf("calendar rejected: %s\n", command.error.c_str());
            return true;
    }
    return true;
}

}  // namespace

Snapshot GetSnapshot() {
    std::lock_guard<std::mutex> lock(mutex);
    return snapshot;
}

uint32_t GetSnapshotVersion() {
    std::lock_guard<std::mutex> lock(mutex);
    return snapshot.version;
}

void SetScreenVisible(bool visible) {
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (visible && !screen_visible && xTaskGetTickCount() - last_fetch > kShowRefreshGap) {
            refresh_wanted = true;
        }
        screen_visible = visible;
    }
    Wake();
}

void ShowMonth(int year, int month) {
    if (month < 1 || month > 12) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(mutex);
        wanted_year = year;
        wanted_month = month;
    }
    Wake();
}

void RequestRefresh() {
    bool refresh;
    {
        std::lock_guard<std::mutex> lock(mutex);
        refresh = xTaskGetTickCount() - last_fetch > kMinRefreshGap;
        refresh_wanted = refresh_wanted || refresh;
    }
    if (refresh) {
        Wake();
    }
}

void StartCalendar() {
    std::array<Calendar, kMaxCalendars> stored;
    {
        Settings settings(kSettingsNamespace, false);
        for (int slot = 1; slot <= kMaxCalendars; slot++) {
            Calendar calendar;
            calendar.name = settings.GetString(Key("name", slot));
            calendar.color = static_cast<uint32_t>(settings.GetInt(Key("color", slot))) & 0xFFFFFF;
            calendar.url = settings.GetString(Key("url", slot));
            if (calendar_feeds::ValidName(calendar.name) &&
                calendar_feeds::ValidUrl(calendar.url)) {
                stored[slot - 1] = std::move(calendar);
            }
        }
    }
    int count = 0;
    {
        std::lock_guard<std::mutex> lock(mutex);
        calendars = std::move(stored);
        snapshot.calendars = SourcesLocked();
        snapshot.phase = AnyCalendarLocked() ? Phase::kIdle : Phase::kNoCalendars;
        snapshot.version = 1;
        for (const auto& calendar : calendars) {
            count += calendar.url.empty() ? 0 : 1;
        }
    }
    ESP_LOGI(TAG, "%d calendars configured", count);

    AddBellyConsoleHandler(HandleConsoleLine);
    StartBellyConsole();
    xTaskCreate(ClientTask, "calendar", kClientStack, nullptr, 2, &task);
}

}  // namespace calendar_tab
