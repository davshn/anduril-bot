#include "narsil/calendar_client.h"

#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <ctime>
#include <memory>
#include <mutex>
#include <utility>

#include "board.h"
#include "mcp_server.h"
#include "narsil/belly_console.h"
#include "narsil/calendar_voice.h"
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
// The voice answers from the days around today, downloaded apart from the month on screen.
constexpr int kUpcomingDaysBefore = 1;
constexpr int kUpcomingDaysAfter = 32;
constexpr TickType_t kUpcomingPoll = pdMS_TO_TICKS(60 * 60 * 1000);
constexpr TickType_t kUpcomingRetry = pdMS_TO_TICKS(5 * 60 * 1000);
constexpr TickType_t kClockPoll = pdMS_TO_TICKS(30 * 1000);
// Before SNTP sets it, the clock counts from 1970.
constexpr int kFirstValidYear = 2025;
constexpr size_t kMaxDaySaid = 48;

struct Download {
    bool ok = false;
    std::string error;
    std::vector<ical::Event> events;
};

struct Upcoming {
    bool ready = false;
    bool complete = false;  // Every calendar downloaded.
    calendar_view::Date today;
    int64_t from = 0;
    int64_t to = 0;
    std::vector<Entry> events;
    TickType_t fetched = 0;
};

std::mutex mutex;
std::array<Calendar, kMaxCalendars> calendars;
Snapshot snapshot;
Upcoming upcoming;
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
    upcoming = Upcoming{};
    refresh_wanted = true;
}

// Whether every configured calendar is in `sources`, so a day without its events is free.
bool CompleteLocked(const std::vector<Source>& sources) {
    for (int i = 0; i < kMaxCalendars; i++) {
        if (!calendars[i].url.empty() &&
            (i >= static_cast<int>(sources.size()) || !sources[i].loaded)) {
            return false;
        }
    }
    return true;
}

bool Today(calendar_view::Date* today) {
    *today = calendar_view::DateOf(static_cast<int64_t>(time(nullptr)));
    return today->year >= kFirstValidYear;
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

// Downloads every calendar's events of [from, to), by start.
void FetchAll(const std::array<Calendar, kMaxCalendars>& list, int64_t from, int64_t to,
              std::vector<Source>* sources, std::vector<Entry>* events) {
    sources->assign(kMaxCalendars, Source{});
    events->clear();
    for (int i = 0; i < kMaxCalendars; i++) {
        (*sources)[i].name = list[i].name;
        (*sources)[i].color = list[i].color;
        if (list[i].url.empty()) {
            continue;
        }
        Download download = Fetch(list[i].url, from, to);
        (*sources)[i].loaded = download.ok;
        (*sources)[i].error = download.error;
        if (!download.ok) {
            ESP_LOGW(TAG, "Calendar %d: %s", i + 1, download.error.c_str());
        }
        for (auto& event : download.events) {
            events->push_back(Entry{std::move(event), i});
        }
    }
    std::stable_sort(events->begin(), events->end(),
                     [](const Entry& a, const Entry& b) { return a.event.start < b.event.start; });
}

// What is left of `period` since `since`.
TickType_t Remaining(TickType_t since, TickType_t period) {
    TickType_t age = xTaskGetTickCount() - since;
    return age >= period ? 0 : period - age;
}

// Until just after the belly's midnight, when the days around today move on.
TickType_t UntilMidnight() {
    constexpr int64_t kDay = 24 * 60 * 60;
    int64_t now = static_cast<int64_t>(time(nullptr));
    int64_t left = kDay - ((now % kDay) + kDay) % kDay + 1;
    return pdMS_TO_TICKS(static_cast<uint32_t>(left * 1000));
}

TickType_t UpcomingAgeLimitLocked() { return upcoming.complete ? kUpcomingPoll : kUpcomingRetry; }

bool MonthPollDueLocked() {
    return screen_visible && xTaskGetTickCount() - last_fetch >= kVisiblePoll;
}

// Until the next download that falls due without a request.
TickType_t WaitLocked(bool clock_set) {
    if (!AnyCalendarLocked()) {
        return portMAX_DELAY;
    }
    TickType_t wait = kClockPoll;
    if (clock_set) {
        TickType_t upcoming_left =
            upcoming.ready ? Remaining(upcoming.fetched, UpcomingAgeLimitLocked()) : 0;
        wait = std::min(upcoming_left, UntilMidnight());
    }
    if (screen_visible && wanted_year != 0) {
        wait = std::min(wait, Remaining(last_fetch, kVisiblePoll));
    }
    return wait;
}

bool UpcomingDueLocked(const calendar_view::Date& today) {
    return !upcoming.ready || !(upcoming.today == today) ||
           xTaskGetTickCount() - upcoming.fetched >= UpcomingAgeLimitLocked();
}

void ClientTask(void*) {
    NarsilWaitForNetwork();
    while (true) {
        calendar_view::Date today;
        TickType_t wait;
        {
            bool clock_set = Today(&today);
            std::lock_guard<std::mutex> lock(mutex);
            wait = WaitLocked(clock_set);
        }
        ulTaskNotifyTake(pdTRUE, wait);
        bool clock_set = Today(&today);

        bool month_due = false;
        bool upcoming_due = false;
        int year = 0;
        int month = 0;
        uint32_t fetch_generation = 0;
        std::array<Calendar, kMaxCalendars> fetch_calendars;
        {
            std::lock_guard<std::mutex> lock(mutex);
            bool refresh = refresh_wanted;
            refresh_wanted = false;
            if (!AnyCalendarLocked()) {
                continue;
            }
            bool stale = wanted_year != snapshot.year || wanted_month != snapshot.month;
            month_due = wanted_year != 0 && (refresh || stale || MonthPollDueLocked());
            upcoming_due = clock_set && (refresh || UpcomingDueLocked(today));
            if (!month_due && !upcoming_due) {
                continue;
            }
            year = wanted_year;
            month = wanted_month;
            fetch_generation = generation;
            fetch_calendars = calendars;
            if (month_due) {
                snapshot.phase = Phase::kLoading;
                snapshot.version++;
                last_fetch = xTaskGetTickCount();
            }
            if (upcoming_due) {
                upcoming.fetched = xTaskGetTickCount();
            }
        }

        std::vector<Source> sources;
        std::vector<Entry> events;
        if (month_due) {
            int64_t from = 0;
            int64_t to = 0;
            calendar_feeds::MonthWindow(year, month, &from, &to);
            FetchAll(fetch_calendars, from, to, &sources, &events);
            ESP_LOGI(TAG, "%04d-%02d: %u events", year, month,
                     static_cast<unsigned>(events.size()));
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
        if (upcoming_due) {
            int64_t from =
                calendar_view::StartOf(calendar_view::AddDays(today, -kUpcomingDaysBefore));
            int64_t to = calendar_view::StartOf(calendar_view::AddDays(today, kUpcomingDaysAfter));
            FetchAll(fetch_calendars, from, to, &sources, &events);
            ESP_LOGI(TAG, "Upcoming days: %u events", static_cast<unsigned>(events.size()));
            std::lock_guard<std::mutex> lock(mutex);
            if (fetch_generation != generation) {
                continue;
            }
            upcoming.ready = true;
            upcoming.complete = CompleteLocked(sources);
            upcoming.today = today;
            upcoming.from = from;
            upcoming.to = to;
            upcoming.events = std::move(events);
        }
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

ToolResult GetDayTool(const PropertyList& properties) {
    calendar_view::Date today;
    if (!Today(&today)) {
        return std::unexpected("Todavía no sé la fecha; inténtalo en un momento.");
    }
    calendar_view::Date date;
    if (!calendar_voice::ParseDay(properties["day"].value<std::string>(), today, &date)) {
        return std::unexpected(
            "No entendí el día, o su día de la semana no coincide con la fecha. Pídele al dueño "
            "el día con otras palabras, como \"mañana\", \"el viernes\" o \"8 de diciembre\".");
    }
    std::vector<Entry> items;
    std::vector<Source> sources;
    bool known = EventsOn(date, &items, &sources);
    std::vector<std::string> names;
    for (const auto& source : sources) {
        names.push_back(source.name);
    }
    return calendar_voice::DayAnswer(date, items, names, known);
}

}  // namespace

bool EventsOn(const calendar_view::Date& date, std::vector<Entry>* items,
              std::vector<Source>* sources) {
    int64_t from = calendar_view::StartOf(date);
    int64_t to = calendar_view::StartOf(calendar_view::AddDays(date, 1));
    std::lock_guard<std::mutex> lock(mutex);
    *sources = SourcesLocked();
    items->clear();
    if (!AnyCalendarLocked()) {
        return true;
    }
    if (upcoming.ready && upcoming.complete && upcoming.from <= from && to <= upcoming.to) {
        *items = calendar_view::OnDay(date, upcoming.events);
        return true;
    }
    if (snapshot.from < snapshot.to && snapshot.from <= from && to <= snapshot.to &&
        CompleteLocked(snapshot.calendars)) {
        *items = calendar_view::OnDay(date, snapshot.events);
        return true;
    }
    return false;
}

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

    McpServer::GetInstance().AddTool(
        "self.calendar.get_day",
        "One day of the owner's calendar on the belly: whether it is a Colombian holiday and "
        "the owner's events that day, from their Google calendars. Use it for \"¿qué tengo "
        "hoy?\", \"¿tengo algo mañana?\", \"¿el lunes es festivo?\" or \"¿qué hay el 8 de "
        "diciembre?\".\n"
        "day: the day as the owner said it, in Spanish: \"hoy\", \"mañana\", \"pasado "
        "mañana\", \"el lunes\", \"el próximo viernes\", \"el 8\", \"8 de diciembre\" or "
        "\"25 de diciembre de 2027\"; \"\" for today. Never work out the date yourself: the "
        "belly reads it on its own clock.\n"
        "It knows holidays for any day, and events from yesterday to about a month ahead and in "
        "the month shown on the belly. Read only. Summarize the answer briefly, with the times "
        "as the owner would say them.",
        PropertyList(
            {Property("day", kPropertyTypeString, std::string("")).SetMaxLength(kMaxDaySaid)}),
        GetDayTool);
}

}  // namespace calendar_tab
