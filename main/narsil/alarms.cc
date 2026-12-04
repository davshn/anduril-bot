#include "narsil/alarms.h"

#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <ctime>
#include <deque>
#include <functional>
#include <mutex>
#include <vector>

#include "application.h"
#include "assets/lang_config.h"
#include "mcp_server.h"
#include "narsil/alarm_schedule.h"
#include "settings.h"
#ifdef CONFIG_NARSIL_WEBOS_TV
#include "narsil/webos_tv.h"
#endif

#define TAG "Alarms"

namespace {

constexpr char kNamespace[] = "alarms";
constexpr char kKey[] = "list";
constexpr int kTickMs = 200;
constexpr int kTvWaitSeconds = 60;
constexpr int kIdleWaitSeconds = 5 * 60;
constexpr int kStartWaitSeconds = 60;
constexpr int kAttempts = 3;
constexpr int kRetrySeconds = 30;

std::mutex mutex;
std::vector<alarms::Alarm> list;
std::deque<alarms::Alarm> fired;

int64_t Now() { return static_cast<int64_t>(time(nullptr)); }

// Runs with `mutex` held.
void Save() {
    Settings settings(kNamespace, true);
    settings.SetString(kKey, alarms::Serialize(list));
}

void Check() {
    int64_t now = Now();
    if (!alarms::ClockKnown(now)) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex);
    bool changed = false;
    for (auto it = list.begin(); it != list.end();) {
        alarms::Due due = alarms::CheckDue(*it, now);
        if (due.action == alarms::DueAction::kWait) {
            ++it;
            continue;
        }
        changed = true;
        if (due.action == alarms::DueAction::kFire) {
            ESP_LOGI(TAG, "Alarm %d fires: %s", it->id, it->request.c_str());
            if (fired.size() < alarms::kMaxAlarms) {
                fired.push_back(*it);
            } else {
                ESP_LOGW(TAG, "Alarm %d dropped: too many alarms waiting to fire", it->id);
            }
        } else {
            ESP_LOGW(TAG, "Alarm %d skipped: %lld s late", it->id,
                     static_cast<long long>(now - it->next));
        }
        if (due.next == 0) {
            it = list.erase(it);
        } else {
            it->next = due.next;
            ++it;
        }
    }
    if (changed) {
        Save();
    }
}

// Waits until `done`, checking the alarms meanwhile so none is missed.
bool WaitFor(const std::function<bool()>& done, int seconds) {
    for (int tick = 0; tick < seconds * 1000 / kTickMs; tick++) {
        if (done()) {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(kTickMs));
        if (tick % (1000 / kTickMs) == 0) {
            Check();
        }
    }
    return done();
}

#ifdef CONFIG_NARSIL_WEBOS_TV
bool TvOn() {
    TvSnapshot tv = WebOsTvSnapshot();
    return tv.reachable && !tv.power.empty() && tv.power.rfind("off", 0) != 0 &&
           tv.power.find("Standby") == std::string::npos;
}

// The snapshot can be minutes old, so the TV is always woken; Wake-on-LAN to a TV that is on
// does nothing.
void WakeTv() {
    TvSnapshot before = WebOsTvSnapshot();
    if (!before.paired) {
        return;
    }
    TvCommandResult result = WebOsTvControl("on", "", -1);
    if (result.job == 0) {
        ESP_LOGW(TAG, "TV not turned on: %s", result.error.c_str());
        return;
    }
    ESP_LOGI(TAG, "TV woken; waiting for it to answer");
    bool on = WaitFor(
        [&before] {
            WebOsTvRefresh();
            return WebOsTvSnapshot().reads != before.reads && TvOn();
        },
        kTvWaitSeconds);
    ESP_LOGI(TAG, "TV %s", on ? "on" : "still not answering; sending the request anyway");
}
#endif

void Fire(const alarms::Alarm& alarm) {
    auto& app = Application::GetInstance();
#ifdef CONFIG_NARSIL_WEBOS_TV
    if (alarm.tv) {
        WakeTv();
    }
#endif
    std::string text = alarms::FireText(alarm);
    for (int attempt = 1; attempt <= kAttempts; attempt++) {
        if (!WaitFor([&app] { return app.GetDeviceState() == kDeviceStateIdle; },
                     kIdleWaitSeconds)) {
            ESP_LOGW(TAG, "Alarm %d: the belly stayed busy", alarm.id);
            break;
        }
        app.InvokeText(text);
        // A slow connection stays in Connecting; only a return to Idle means it failed.
        bool started = false;
        bool left_idle = false;
        WaitFor(
            [&app, &started, &left_idle] {
                DeviceState state = app.GetDeviceState();
                left_idle = left_idle || state != kDeviceStateIdle;
                started = state == kDeviceStateListening || state == kDeviceStateSpeaking;
                return started || (left_idle && state == kDeviceStateIdle);
            },
            kStartWaitSeconds);
        if (started) {
            return;
        }
        ESP_LOGW(TAG, "Alarm %d: no conversation (attempt %d)", alarm.id, attempt);
        if (attempt < kAttempts) {
            WaitFor([] { return false; }, kRetrySeconds);
        }
    }
    app.Schedule([text]() {
        Application::GetInstance().Alert("Alarma", text.c_str(), "", Lang::Sounds::OGG_POPUP);
    });
}

void AlarmTask(void*) {
    while (true) {
        Check();
        alarms::Alarm alarm;
        bool pending = false;
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (!fired.empty()) {
                alarm = fired.front();
                fired.pop_front();
                pending = true;
            }
        }
        if (pending) {
            Fire(alarm);
        } else {
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
    }
}

ToolResult SetTool(const PropertyList& properties) {
    alarms::SetRequest request;
    request.hour = properties["hour"].value<int>();
    request.minute = properties["minute"].value<int>();
    request.in_minutes = properties["in_minutes"].value<int>();
    request.period = properties["period"].value<std::string>();
    request.day = properties["day"].value<std::string>();
    request.repeat = properties["repeat"].value<std::string>();
    request.request = properties["request"].value<std::string>();
    request.tv = properties["tv"].value<bool>();
    ESP_LOGI(TAG, "Tool self.alarm.set: %d:%02d, in %d min, period \"%s\", day \"%s\", %s, tv %d",
             request.hour, request.minute, request.in_minutes, request.period.c_str(),
             request.day.c_str(), request.repeat.c_str(), request.tv ? 1 : 0);
#ifndef CONFIG_NARSIL_WEBOS_TV
    if (request.tv) {
        return std::unexpected(std::string("Este belly no controla la TV."));
    }
#endif
    std::lock_guard<std::mutex> lock(mutex);
    alarms::AddResult result = alarms::Add(list, request, Now());
    if (!result.error.empty()) {
        return std::unexpected(result.error);
    }
    Save();
    ESP_LOGI(TAG, "%s", result.text.c_str());
    return result.text;
}

ToolResult ListTool(const PropertyList&) {
    std::lock_guard<std::mutex> lock(mutex);
    if (!alarms::ClockKnown(Now())) {
        return std::unexpected(std::string("Todavía no sé la hora; inténtalo en un momento."));
    }
    return alarms::ListText(list, Now());
}

ToolResult CancelTool(const PropertyList& properties) {
    int id = properties["id"].value<int>();
    std::lock_guard<std::mutex> lock(mutex);
    size_t before = list.size();
    std::string text = alarms::Cancel(list, id);
    if (list.size() == before) {
        return std::unexpected(text);
    }
    Save();
    ESP_LOGI(TAG, "%s", text.c_str());
    return text;
}

void RegisterTools() {
    auto& server = McpServer::GetInstance();
    server.AddTool(
        "self.alarm.set",
        "Set an alarm on the belly. At that time on the belly's own clock, the belly sends "
        "you \"Alarma: \" and the request, as if the owner said it, and you carry it out then "
        "with the usual tools (light, TV, play_song...). Use it for \"pon una alarma\", "
        "\"despiértame a las 7 con música\", \"a las 6 prende la luz\" or \"en 20 minutos "
        "apaga la tele\". Never work out the date or the time yourself: pass what the owner "
        "said, and the belly resolves it.\n"
        "hour and minute: the time said, hour 0-23 or 1-12 with period; hour -1 when the "
        "owner gave minutes from now.\n"
        "in_minutes: for \"en 20 minutos\" or \"en una hora\" (60); otherwise 0.\n"
        "period: \"am\" for de la mañana or madrugada, \"pm\" for de la tarde or noche, \"\" "
        "when not said: the belly takes whichever comes first.\n"
        "day: \"\" unless the owner names one: \"hoy\", \"mañana\" or a weekday (\"lunes\"...).\n"
        "repeat: \"once\", \"daily\" (todos los días), \"weekdays\" (de lunes a viernes, entre "
        "semana) or \"weekends\" (los fines de semana).\n"
        "request: what to do, in the owner's words without the time, such as \"prende la tele "
        "y pon música de Carlos Vives\" or \"prende la luz\", with names spelled right: fix what "
        "speech recognition got wrong (\"Su Da Estéreo\" is \"Soda Stereo\"), because nobody "
        "may be there to correct it when the alarm fires. Never \"Alarma\" or the time alone: "
        "when the owner did not say what to do, ask before calling this tool.\n"
        "tv: true when the request uses the TV (music, a video or the TV itself).\n"
        "The answer says when it fires and the belly's time: repeat it in one short sentence.",
        PropertyList({Property("hour", kPropertyTypeInteger, -1, -1, 23),
                      Property("minute", kPropertyTypeInteger, 0, 0, 59),
                      Property("in_minutes", kPropertyTypeInteger, 0, 0, 1440),
                      Property("period", kPropertyTypeString, std::string("")).SetMaxLength(4),
                      Property("day", kPropertyTypeString, std::string("")).SetMaxLength(16),
                      Property("repeat", kPropertyTypeString, std::string("")).SetMaxLength(12),
                      Property("request", kPropertyTypeString).SetMaxLength(alarms::kMaxRequest),
                      Property("tv", kPropertyTypeBoolean, false)}),
        SetTool);
    server.AddTool(
        "self.alarm.list",
        "The belly's current time and date, then each alarm: its id, when it fires next, "
        "whether it repeats, and its request. Use it for \"¿qué alarmas tengo?\", and to find "
        "the id before cancelling an alarm the owner names by its time or action.",
        PropertyList(), ListTool);
    server.AddTool(
        "self.alarm.cancel",
        "Cancel alarm `id` (from self.alarm.list), or every alarm with id 0 when the owner "
        "asks to cancel them all.",
        PropertyList({Property("id", kPropertyTypeInteger, 0, 99)}), CancelTool);
}

}  // namespace

void StartAlarms() {
    {
        Settings settings(kNamespace, false);
        list = alarms::Parse(settings.GetString(kKey));
    }
    RegisterTools();
    xTaskCreate(AlarmTask, "alarms", 6144, nullptr, 2, nullptr);
    ESP_LOGI(TAG, "%u alarm(s)", static_cast<unsigned>(list.size()));
}

AlarmPreview AlarmsNext() {
    std::lock_guard<std::mutex> lock(mutex);
    const alarms::Alarm* next = alarms::Next(list);
    if (next == nullptr) {
        return {};
    }
    return {next->id, alarms::ShortLabel(*next, Now())};
}

std::string AlarmsCancel(int id) {
    std::lock_guard<std::mutex> lock(mutex);
    size_t before = list.size();
    std::string text = alarms::Cancel(list, id);
    if (list.size() != before) {
        Save();
        ESP_LOGI(TAG, "%s (touchscreen)", text.c_str());
    }
    return text;
}
