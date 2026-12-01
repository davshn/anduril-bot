#include "narsil/magic_home.h"

#include <esp_log.h>
#include <cJSON.h>
#include <fcntl.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <lwip/sockets.h>

#include <algorithm>
#include <cerrno>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "mcp_server.h"
#include "narsil/magic_home_protocol.h"
#include "narsil/narsil_network.h"
#include "settings.h"

#define TAG "MagicHome"

namespace {

using magic_home::Device;
using magic_home::Frame;
using magic_home::State;
using magic_home::Wire;

constexpr const char* kSettingsNamespace = "magic_home";
constexpr const char* kSelectedMacKey = "mac";
constexpr size_t kMaxJobs = 4;
constexpr size_t kMaxCandidates = 16;
constexpr int kConnectTimeoutMs = 1500;
constexpr int kIoTimeoutMs = 1500;
constexpr int kDiscoveryRounds = 6;
constexpr int kDiscoveryRoundMs = 400;
constexpr int kDiscoveryTailMs = 1000;
constexpr TickType_t kRetryDiscovery = pdMS_TO_TICKS(30 * 1000);
constexpr TickType_t kRefreshDiscovery = pdMS_TO_TICKS(10 * 60 * 1000);
constexpr TickType_t kFrameGap = pdMS_TO_TICKS(50);
constexpr TickType_t kBlinkStep = pdMS_TO_TICKS(500);

enum class JobKind { kDiscover, kRefresh, kSet, kBlink };

struct Job {
    JobKind kind;
    magic_home::Request request;
    std::string mac;
};

struct Shared {
    std::mutex mutex;
    std::deque<Job> jobs;
    std::vector<Device> candidates;
    std::string selected_mac;
    std::optional<State> state;
    bool reachable = false;
    std::string last_error;
};

Shared shared;
TaskHandle_t task = nullptr;

bool Enqueue(Job job) {
    {
        std::lock_guard<std::mutex> lock(shared.mutex);
        if (shared.jobs.size() >= kMaxJobs) {
            return false;
        }
        shared.jobs.push_back(std::move(job));
    }
    xTaskNotifyGive(task);
    return true;
}

std::optional<Job> NextJob() {
    std::lock_guard<std::mutex> lock(shared.mutex);
    if (shared.jobs.empty()) {
        return std::nullopt;
    }
    Job job = std::move(shared.jobs.front());
    shared.jobs.pop_front();
    return job;
}

std::string IpForMac(const std::string& mac) {
    std::lock_guard<std::mutex> lock(shared.mutex);
    for (const auto& device : shared.candidates) {
        if (device.mac == mac) {
            return device.ip;
        }
    }
    return "";
}

void SetTimeouts(int sock, int milliseconds) {
    timeval timeout{milliseconds / 1000, (milliseconds % 1000) * 1000};
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
}

struct DiscoveryStats {
    int sent = 0;
    int replies = 0;
    std::string unrecognized;
};

std::string Printable(std::string_view text) {
    std::string out;
    for (char c : text.substr(0, 64)) {
        out.push_back(c >= 0x20 && c < 0x7F ? c : '.');
    }
    return out;
}

void Listen(int sock, int milliseconds, std::vector<Device>* found, DiscoveryStats* stats) {
    TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(milliseconds);
    char buffer[128];
    while (xTaskGetTickCount() < deadline && found->size() < kMaxCandidates) {
        sockaddr_in from{};
        socklen_t from_size = sizeof(from);
        int length = recvfrom(sock, buffer, sizeof(buffer), 0, reinterpret_cast<sockaddr*>(&from),
                              &from_size);
        if (length <= 0) {
            continue;
        }
        std::string_view reply(buffer, length);
        if (reply == magic_home::kDiscoveryMessage) {
            continue;
        }
        stats->replies++;
        auto device = magic_home::ParseDiscoveryReply(reply);
        if (!device) {
            if (stats->unrecognized.empty()) {
                char ip[16];
                inet_ntoa_r(from.sin_addr, ip, sizeof(ip));
                stats->unrecognized = Printable(reply) + " from " + ip;
            }
            continue;
        }
        if (std::none_of(found->begin(), found->end(),
                         [&](const Device& d) { return d.mac == device->mac; })) {
            found->push_back(*device);
        }
    }
}

// Discovery as flux_led's BulbScanner does it: from source port 48899 when it is free
// (older controllers answer to that port), repeated six times, to the limited broadcast
// address and, here, also to the subnet's directed broadcast.
std::vector<Device> Discover() {
    std::vector<Device> found;
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        return found;
    }
    int enable = 1;
    setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &enable, sizeof(enable));
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &enable, sizeof(enable));
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(magic_home::kDiscoveryPort);
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    bool bound = bind(sock, reinterpret_cast<sockaddr*>(&local), sizeof(local)) == 0;
    SetTimeouts(sock, 100);
    std::vector<uint32_t> targets = {htonl(INADDR_BROADCAST)};
    uint32_t subnet = NarsilSubnetBroadcast();
    if (subnet != 0 && subnet != targets.front()) {
        targets.push_back(subnet);
    }
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(magic_home::kDiscoveryPort);
    const std::string message = magic_home::kDiscoveryMessage;
    DiscoveryStats stats;
    for (int round = 0; round < kDiscoveryRounds; round++) {
        for (uint32_t target : targets) {
            to.sin_addr.s_addr = target;
            if (sendto(sock, message.data(), message.size(), 0, reinterpret_cast<sockaddr*>(&to),
                       sizeof(to)) > 0) {
                stats.sent++;
            }
        }
        Listen(sock, kDiscoveryRoundMs, &found, &stats);
    }
    Listen(sock, kDiscoveryTailMs, &found, &stats);
    close(sock);
    char subnet_text[16] = "none";
    if (subnet != 0) {
        in_addr address{};
        address.s_addr = subnet;
        inet_ntoa_r(address, subnet_text, sizeof(subnet_text));
    }
    ESP_LOGI(TAG,
             "Discovery: %d packet(s) sent to 255.255.255.255 and %s from port %s, %d reply(ies), "
             "%u Magic Home device(s)",
             stats.sent, subnet_text, bound ? "48899" : "(any)", stats.replies,
             (unsigned)found.size());
    if (!stats.unrecognized.empty()) {
        ESP_LOGI(TAG, "Discovery: unrecognized reply \"%s\"", stats.unrecognized.c_str());
    }
    std::sort(found.begin(), found.end(),
              [](const Device& a, const Device& b) { return a.mac < b.mac; });
    return found;
}

int Connect(const std::string& ip) {
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(magic_home::kControlPort);
    if (inet_pton(AF_INET, ip.c_str(), &address.sin_addr) != 1) {
        return -1;
    }
    int sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock < 0) {
        return -1;
    }
    int flags = fcntl(sock, F_GETFL, 0);
    fcntl(sock, F_SETFL, flags | O_NONBLOCK);
    int result = connect(sock, reinterpret_cast<sockaddr*>(&address), sizeof(address));
    if (result < 0 && errno == EINPROGRESS) {
        fd_set writable;
        FD_ZERO(&writable);
        FD_SET(sock, &writable);
        timeval timeout{kConnectTimeoutMs / 1000, (kConnectTimeoutMs % 1000) * 1000};
        result = select(sock + 1, nullptr, &writable, nullptr, &timeout) == 1 ? 0 : -1;
        if (result == 0) {
            int error = 0;
            socklen_t size = sizeof(error);
            getsockopt(sock, SOL_SOCKET, SO_ERROR, &error, &size);
            result = error == 0 ? 0 : -1;
        }
    }
    if (result < 0) {
        close(sock);
        return -1;
    }
    fcntl(sock, F_SETFL, flags);
    SetTimeouts(sock, kIoTimeoutMs);
    return sock;
}

bool SendFrame(int sock, const Frame& frame) {
    return send(sock, frame.data(), frame.size(), 0) == static_cast<int>(frame.size());
}

std::optional<State> QueryState(int sock) {
    if (!SendFrame(sock, magic_home::StateQuery())) {
        return std::nullopt;
    }
    uint8_t buffer[magic_home::kStateLength];
    size_t received = 0;
    while (received < sizeof(buffer)) {
        int length = recv(sock, buffer + received, sizeof(buffer) - received, 0);
        if (length <= 0) {
            return std::nullopt;
        }
        received += length;
    }
    return magic_home::ParseState(buffer, received);
}

void RecordResult(const std::optional<State>& state, const std::string& error) {
    std::lock_guard<std::mutex> lock(shared.mutex);
    shared.reachable = state.has_value();
    if (state) {
        shared.state = state;
    }
    shared.last_error = error;
}

void RunDiscover() {
    auto found = Discover();
    std::lock_guard<std::mutex> lock(shared.mutex);
    if (!found.empty() || shared.candidates.empty()) {
        shared.candidates = std::move(found);
    }
}

// Runs a job against the selected light (or the device `mac` names).
void RunOnDevice(const Job& job) {
    std::string mac = job.mac;
    if (mac.empty()) {
        std::lock_guard<std::mutex> lock(shared.mutex);
        mac = shared.selected_mac;
    }
    if (mac.empty()) {
        return;
    }
    std::string ip = IpForMac(mac);
    if (ip.empty()) {
        RunDiscover();
        ip = IpForMac(mac);
    }
    int sock = ip.empty() ? -1 : Connect(ip);
    if (sock < 0) {
        ESP_LOGW(TAG, "Light %s did not answer", mac.c_str());
        if (job.mac.empty()) {
            RecordResult(std::nullopt, "the light did not answer on the network");
        }
        return;
    }
    auto state = QueryState(sock);
    std::string error;
    if (!state) {
        error = "the light answered with an unknown state";
    } else if (job.kind == JobKind::kSet) {
        Wire wire = magic_home::WireFor(state->model, state->version);
        auto plan = magic_home::PlanRequest(*state, wire, job.request);
        error = plan.error;
        for (const auto& frame : plan.frames) {
            if (!SendFrame(sock, frame)) {
                error = "sending to the light failed";
                break;
            }
            vTaskDelay(kFrameGap);
        }
        vTaskDelay(pdMS_TO_TICKS(300));
        if (auto after = QueryState(sock)) {
            state = after;
        }
    } else if (job.kind == JobKind::kBlink) {
        for (int i = 0; i < 3; i++) {
            SendFrame(sock, magic_home::PowerCommand(!state->on));
            vTaskDelay(kBlinkStep);
            SendFrame(sock, magic_home::PowerCommand(state->on));
            vTaskDelay(kBlinkStep);
        }
    }
    close(sock);
    if (state) {
        ESP_LOGI(TAG, "Light %s: model 0x%02x v%u, %s", mac.c_str(), state->model, state->version,
                 state->on ? "on" : "off");
    }
    if (!error.empty()) {
        ESP_LOGW(TAG, "Light %s: %s", mac.c_str(), error.c_str());
    }
    if (job.mac.empty()) {
        RecordResult(state, error);
    }
}

void DropJobs(const char* reason) {
    std::lock_guard<std::mutex> lock(shared.mutex);
    if (!shared.jobs.empty()) {
        shared.jobs.clear();
        shared.last_error = reason;
    }
}

void MagicHomeTask(void*) {
    NarsilWaitForNetwork();
    TickType_t wait = 0;
    while (true) {
        bool woken = ulTaskNotifyTake(pdTRUE, wait) > 0;
        if (!NarsilNetworkReady()) {
            DropJobs("the belly is not connected to the network");
            wait = kRetryDiscovery;
            continue;
        }
        if (!woken) {
            RunDiscover();
            Job refresh{JobKind::kRefresh, {}, ""};
            RunOnDevice(refresh);
            std::lock_guard<std::mutex> lock(shared.mutex);
            wait = shared.candidates.empty() ? kRetryDiscovery : kRefreshDiscovery;
            continue;
        }
        while (auto job = NextJob()) {
            if (job->kind == JobKind::kDiscover) {
                RunDiscover();
            } else {
                RunOnDevice(*job);
            }
        }
    }
}

std::string HexColor(const State& state) {
    char text[8];
    snprintf(text, sizeof(text), "#%02x%02x%02x", state.red, state.green, state.blue);
    return text;
}

std::string PrintAndFree(cJSON* json) {
    char* text = cJSON_PrintUnformatted(json);
    std::string result = text ? text : "{}";
    cJSON_free(text);
    cJSON_Delete(json);
    return result;
}

std::string StatusJson() {
    cJSON* json = cJSON_CreateObject();
    std::lock_guard<std::mutex> lock(shared.mutex);
    cJSON_AddBoolToObject(json, "set_up", !shared.selected_mac.empty());
    cJSON_AddBoolToObject(json, "reachable", shared.reachable);
    if (shared.state) {
        const State& state = *shared.state;
        Wire wire = magic_home::WireFor(state.model, state.version);
        cJSON_AddBoolToObject(json, "on", state.on);
        if (state.red || state.green || state.blue) {
            cJSON_AddStringToObject(json, "color", HexColor(state).c_str());
        } else if (state.warm_white || state.cool_white) {
            cJSON_AddStringToObject(
                json, "color",
                state.warm_white >= state.cool_white ? "blanco cálido" : "blanco frío");
        }
        cJSON_AddNumberToObject(json, "brightness", magic_home::BrightnessPercent(state));
        char model[8];
        snprintf(model, sizeof(model), "0x%02x", state.model);
        cJSON_AddStringToObject(json, "model", model);
        cJSON_AddNumberToObject(json, "firmware", state.version);
        cJSON_AddBoolToObject(json, "supported", wire != Wire::kUnsupported);
    }
    if (!shared.last_error.empty()) {
        cJSON_AddStringToObject(json, "last_error", shared.last_error.c_str());
    }
    return PrintAndFree(json);
}

std::string CandidatesJson() {
    cJSON* json = cJSON_CreateObject();
    cJSON* devices = cJSON_AddArrayToObject(json, "devices");
    std::lock_guard<std::mutex> lock(shared.mutex);
    for (size_t i = 0; i < shared.candidates.size(); i++) {
        const Device& device = shared.candidates[i];
        cJSON* item = cJSON_CreateObject();
        cJSON_AddNumberToObject(item, "index", static_cast<double>(i));
        cJSON_AddStringToObject(item, "mac", device.mac.c_str());
        cJSON_AddStringToObject(item, "model", device.model.c_str());
        cJSON_AddBoolToObject(item, "selected", device.mac == shared.selected_mac);
        cJSON_AddItemToArray(devices, item);
    }
    if (shared.candidates.empty()) {
        cJSON_AddStringToObject(json, "note",
                                "No Magic Home device found yet; searching again. Ask again in a "
                                "few seconds.");
    }
    return PrintAndFree(json);
}

std::optional<Device> Candidate(int index) {
    std::lock_guard<std::mutex> lock(shared.mutex);
    if (index < 0 || index >= static_cast<int>(shared.candidates.size())) {
        return std::nullopt;
    }
    return shared.candidates[index];
}

void SaveSelection(const std::string& mac) {
    Settings settings(kSettingsNamespace, true);
    if (mac.empty()) {
        settings.EraseKey(kSelectedMacKey);
    } else {
        settings.SetString(kSelectedMacKey, mac);
    }
    std::lock_guard<std::mutex> lock(shared.mutex);
    shared.selected_mac = mac;
    shared.state.reset();
    shared.reachable = false;
    shared.last_error.clear();
}

ToolResult SetLight(const PropertyList& properties) {
    magic_home::Request request;
    request.power = properties["power"].value<std::string>();
    request.color = properties["color"].value<std::string>();
    request.brightness = properties["brightness"].value<int>();
    ESP_LOGI(TAG, "Tool self.light.set: power \"%s\", color \"%s\", brightness %d",
             request.power.c_str(), request.color.c_str(), request.brightness);
    State known;
    Wire wire = Wire::k8Byte;
    {
        std::lock_guard<std::mutex> lock(shared.mutex);
        if (shared.selected_mac.empty()) {
            return std::unexpected(
                std::string("The room light is not set up yet: use self.light.setup first."));
        }
        if (shared.state) {
            known = *shared.state;
            wire = magic_home::WireFor(known.model, known.version);
        }
    }
    auto check = magic_home::PlanRequest(known, wire, request);
    if (!check.error.empty() && check.frames.empty()) {
        return std::unexpected(check.error);
    }
    if (!Enqueue(Job{JobKind::kSet, request, ""})) {
        return std::unexpected(std::string("The light is busy; try again in a moment."));
    }
    return std::string("Sent to the room light.");
}

ToolResult GetStatus(const PropertyList&) {
    ESP_LOGI(TAG, "Tool self.light.get_status");
    Enqueue(Job{JobKind::kRefresh, {}, ""});
    return StatusJson();
}

ToolResult Setup(const PropertyList& properties) {
    std::string action = properties["action"].value<std::string>();
    int index = properties["index"].value<int>();
    ESP_LOGI(TAG, "Tool self.light.setup: %s %d", action.c_str(), index);
    if (action == "list") {
        Enqueue(Job{JobKind::kDiscover, {}, ""});
        return CandidatesJson();
    }
    if (action == "forget") {
        SaveSelection("");
        return std::string("The room light is no longer set up.");
    }
    auto device = Candidate(index);
    if (!device) {
        return std::unexpected(std::string("No device with that index: use action \"list\"."));
    }
    if (action == "blink") {
        if (!Enqueue(Job{JobKind::kBlink, {}, device->mac})) {
            return std::unexpected(std::string("The light is busy; try again in a moment."));
        }
        return std::string("Device " + std::to_string(index) + " is blinking three times.");
    }
    if (action == "select") {
        SaveSelection(device->mac);
        Enqueue(Job{JobKind::kRefresh, {}, ""});
        ESP_LOGI(TAG, "Room light set to %s", device->mac.c_str());
        return std::string("Device " + std::to_string(index) + " is now the room light.");
    }
    return std::unexpected(std::string("action must be list, blink, select or forget"));
}

void RegisterTools() {
    auto& server = McpServer::GetInstance();
    server.AddTool(
        "self.light.set",
        "Control the room light: the owner's Magic Home lights in this room, and nothing else. "
        "Use it for requests such as \"apaga la luz\", \"enciende la luz\", \"pon la luz en "
        "azul\" or \"baja el brillo\".\n"
        "power: \"on\", \"off\", or \"\" to leave it as it is.\n"
        "color: \"\" to keep it, a color name (rojo, verde, azul, amarillo, naranja, morado, "
        "lila, rosado, fucsia, cian, turquesa, celeste, blanco, blanco cálido, blanco frío) or "
        "#RRGGBB. Setting a color turns the light on.\n"
        "brightness: 1-100 percent, 0 turns the light off, -1 keeps it. For \"sube el brillo\" "
        "or \"baja el brillo\", read the current brightness with self.light.get_status and move "
        "it by about 25.\n"
        "The command runs in the background; confirm it briefly.",
        PropertyList({Property("power", kPropertyTypeString, std::string("")).SetMaxLength(8),
                      Property("color", kPropertyTypeString, std::string("")).SetMaxLength(32),
                      Property("brightness", kPropertyTypeInteger, -1, -1, 100)}),
        SetLight);
    server.AddTool(
        "self.light.get_status",
        "The room light as it is now: whether it is set up and reachable, on or off, its color, "
        "its brightness (0-100), and the model of the Magic Home controller.",
        PropertyList(), GetStatus);
    server.AddTool(
        "self.light.setup",
        "One-time setup of which Magic Home device on the home network is the room light; "
        "devices in other rooms are never controlled. Call it with action \"list\" right away "
        "when the owner says \"configura la luz\" or when self.light.set answers that the light "
        "is not set up; do not ask which light first.\n"
        "action \"list\": the devices found (index, MAC, model) and which one is selected.\n"
        "action \"blink\": blink device `index` three times so the owner can see which it is.\n"
        "action \"select\": make device `index` the room light; it is remembered across "
        "restarts.\n"
        "action \"forget\": clear the choice.\n"
        "Guide the owner: list the devices, blink them one at a time and ask whether that one is "
        "the room light, then select the one they confirm.",
        PropertyList(
            {Property("action", kPropertyTypeString).SetMaxLength(8),
             Property("index", kPropertyTypeInteger, 0, 0, static_cast<int>(kMaxCandidates) - 1)}),
        Setup);
}

}  // namespace

void StartMagicHome() {
    {
        Settings settings(kSettingsNamespace, false);
        shared.selected_mac = settings.GetString(kSelectedMacKey);
    }
    xTaskCreate(MagicHomeTask, "magic_home", 6144, nullptr, 2, &task);
    RegisterTools();
    ESP_LOGI(TAG, "Room light %s",
             shared.selected_mac.empty() ? "not set up" : shared.selected_mac.c_str());
}
