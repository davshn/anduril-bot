#include "narsil/webos_tv.h"

#include <esp_crt_bundle.h>
#include <esp_log.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <esp_tls.h>
#include <cJSON.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <lwip/sockets.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>

#include <fcntl.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "mcp_server.h"
#include "narsil/narsil_network.h"
#include "narsil/webos_protocol.h"
#include "narsil/youtube_lounge.h"
#include "settings.h"
#include "web_search_format.h"

#ifdef CONFIG_NARSIL_HEAD_LINK
#include <esp_heap_caps.h>

#include <cstdint>
#include <cstdlib>
#include <new>

#include "narsil/head_link.h"
#include "narsil/lyrics.h"
#include "narsil/track_lookup.h"
#endif

#define TAG "WebOsTv"

namespace {

using webos::Choice;
using webos::Command;
using webos::Tv;

constexpr const char* kSettingsNamespace = "webos_tv";
constexpr size_t kMaxJobs = 4;
constexpr size_t kMaxCandidates = 8;
constexpr size_t kMaxChoices = 64;
constexpr size_t kMaxMessage = 256 * 1024;
constexpr int kConnectTimeoutMs = 4000;
constexpr int kReadTimeoutMs = 8000;
constexpr int kPairTimeoutMs = 60000;
constexpr int kSsdpListenMs = 3000;
constexpr int kDefaultVolumeStep = 5;
constexpr int kHttpId = 6;
constexpr int kDialTimeoutMs = 3000;
constexpr int kLoungeTimeoutMs = 10000;
constexpr size_t kMaxHttpReply = 64 * 1024;
constexpr int kScreenWaitMs = 10000;
constexpr int kOnlineWaitMs = 5000;
constexpr int kPollMs = 500;
constexpr const char* kLoungeName = "Andúril";
constexpr TickType_t kFirstRefresh = pdMS_TO_TICKS(20 * 1000);
constexpr TickType_t kRefreshPeriod = pdMS_TO_TICKS(10 * 60 * 1000);
constexpr TickType_t kStatusRefreshGap = pdMS_TO_TICKS(30 * 1000);

enum class JobKind {
    kDiscover,
    kPair,
    kCommand,
    kRefresh,
    kMusicAsk,
    kMusicRejoin,
    kMusicClosedCheck,
    kMusicFollow
};

struct Job {
    JobKind kind;
    Command command;
    Tv tv;
    // The music generation or request a music job was queued for, so a late job drops itself.
    uint32_t serial = 0;
    // Set by Enqueue: callers of WebOsTvControl follow their command by it.
    uint32_t id = 0;
};

struct Shared {
    std::mutex mutex;
    std::deque<Job> jobs;
    uint32_t last_job = 0;
    uint32_t running_job = 0;
    webos::JobOutcomes outcomes;
    TickType_t last_refresh = 0;
    uint32_t reads = 0;
    std::vector<Tv> candidates;
    std::string usn;
    std::string name;
    std::string ip;
    std::string key;
    std::string pin;
    std::string macs;
    bool pairing = false;
    bool reachable = false;
    std::string power;
    int volume = -1;
    bool muted = false;
    std::string app;
    std::vector<Choice> apps;
    std::vector<Choice> inputs;
    std::string last_error;
};

Shared shared;
TaskHandle_t task = nullptr;

// Read and written only by the TV task, around one TLS handshake at a time.
std::string expected_pin;
std::string seen_pin;
// Read and written only by the TV task: the TV refused the signed manifest once since boot.
bool prefer_unsigned = false;

std::string Hex(const uint8_t* data, size_t length) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string out;
    for (size_t i = 0; i < length; i++) {
        out.push_back(kDigits[data[i] >> 4]);
        out.push_back(kDigits[data[i] & 0x0F]);
    }
    return out;
}

// Trusts the TV's self-signed certificate only when its SHA-256 matches the one
// saved at pairing; during pairing (no pin yet) it records the certificate seen.
int PinVerify(void*, mbedtls_x509_crt* crt, int depth, uint32_t* flags) {
    if (depth != 0) {
        *flags = 0;
        return 0;
    }
    uint8_t hash[32];
    size_t length = 0;
    if (psa_hash_compute(PSA_ALG_SHA_256, crt->raw.p, crt->raw.len, hash, sizeof(hash), &length) !=
        PSA_SUCCESS) {
        *flags |= MBEDTLS_X509_BADCERT_NOT_TRUSTED;
        return 0;
    }
    seen_pin = Hex(hash, length);
    if (expected_pin.empty() || expected_pin == seen_pin) {
        *flags = 0;
    } else {
        *flags |= MBEDTLS_X509_BADCERT_NOT_TRUSTED;
    }
    return 0;
}

esp_err_t AttachPinned(void* conf) {
    esp_err_t err = esp_crt_bundle_attach(conf);
    mbedtls_ssl_conf_verify(static_cast<mbedtls_ssl_config*>(conf), PinVerify, nullptr);
    return err;
}

class Link {
public:
    ~Link() { Close(); }

    bool Open(const std::string& ip, bool secure, const std::string& pin) {
        Close();
        expected_pin = pin;
        seen_pin.clear();
        tls_ = esp_tls_init();
        if (tls_ == nullptr) {
            return false;
        }
        esp_tls_cfg_t cfg = {};
        cfg.timeout_ms = kConnectTimeoutMs;
        if (secure) {
            cfg.crt_bundle_attach = AttachPinned;
            cfg.skip_common_name = true;
        } else {
            cfg.is_plain_tcp = true;
        }
        uint16_t port = secure ? webos::kSecurePort : webos::kPlainPort;
        if (esp_tls_conn_new_sync(ip.c_str(), ip.size(), port, &cfg, tls_) != 1) {
            Close();
            return false;
        }
        int fd = -1;
        if (esp_tls_get_conn_sockfd(tls_, &fd) == ESP_OK && fd >= 0) {
            timeval timeout{0, 200 * 1000};
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        }
        uint8_t nonce[16];
        esp_fill_random(nonce, sizeof(nonce));
        if (!Write(webos::HandshakeRequest(ip, port, webos::Base64(nonce, sizeof(nonce))))) {
            Close();
            return false;
        }
        TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(kReadTimeoutMs);
        size_t end;
        while ((end = buffer_.find("\r\n\r\n")) == std::string::npos) {
            if (buffer_.size() > 4096 || !Fill(deadline)) {
                Close();
                return false;
            }
        }
        if (!webos::IsHandshakeAccepted(buffer_)) {
            Close();
            return false;
        }
        buffer_.erase(0, end + 4);
        secure_ = secure;
        return true;
    }

    bool SendText(const std::string& text) { return SendFrame(webos::Opcode::kText, text); }

    std::optional<std::string> ReadText(int timeout_ms) {
        TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(timeout_ms);
        std::string message;
        while (true) {
            webos::Frame frame;
            auto status = webos::DecodeFrame(reinterpret_cast<const uint8_t*>(buffer_.data()),
                                             buffer_.size(), kMaxMessage, &frame);
            if (status == webos::DecodeStatus::kError) {
                return std::nullopt;
            }
            if (status == webos::DecodeStatus::kNeedMore) {
                if (!Fill(deadline)) {
                    return std::nullopt;
                }
                continue;
            }
            buffer_.erase(0, frame.consumed);
            switch (frame.opcode) {
                case webos::Opcode::kPing:
                    SendFrame(webos::Opcode::kPong, frame.payload);
                    break;
                case webos::Opcode::kClose:
                    return std::nullopt;
                case webos::Opcode::kText:
                case webos::Opcode::kContinuation:
                    if (message.size() + frame.payload.size() > kMaxMessage) {
                        return std::nullopt;
                    }
                    message += frame.payload;
                    if (frame.fin) {
                        return message;
                    }
                    break;
                default:
                    break;
            }
        }
    }

    bool secure() const { return secure_; }

private:
    void Close() {
        if (tls_ != nullptr) {
            esp_tls_conn_destroy(tls_);
            tls_ = nullptr;
        }
        buffer_.clear();
    }

    // esp-tls returns its WANT codes on TLS and -1 with errno EAGAIN on plain TCP.
    static bool ShouldRetry(ssize_t result) {
        return result == ESP_TLS_ERR_SSL_WANT_READ || result == ESP_TLS_ERR_SSL_WANT_WRITE ||
               result == ESP_TLS_ERR_SSL_TIMEOUT ||
               (result == -1 && (errno == EAGAIN || errno == EWOULDBLOCK));
    }

    bool Write(const std::string& data) {
        TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(kReadTimeoutMs);
        size_t sent = 0;
        while (sent < data.size()) {
            ssize_t written = esp_tls_conn_write(tls_, data.data() + sent, data.size() - sent);
            if (ShouldRetry(written) && xTaskGetTickCount() < deadline) {
                continue;
            }
            if (written <= 0) {
                return false;
            }
            sent += written;
        }
        return true;
    }

    bool SendFrame(webos::Opcode opcode, const std::string& payload) {
        std::array<uint8_t, 4> mask;
        esp_fill_random(mask.data(), mask.size());
        auto frame = webos::EncodeFrame(opcode, payload, mask);
        return Write(std::string(frame.begin(), frame.end()));
    }

    bool Fill(TickType_t deadline) {
        char chunk[1024];
        while (xTaskGetTickCount() < deadline) {
            ssize_t length = esp_tls_conn_read(tls_, chunk, sizeof(chunk));
            if (length > 0) {
                buffer_.append(chunk, length);
                return true;
            }
            if (!ShouldRetry(length)) {
                return false;
            }
        }
        return false;
    }

    esp_tls_t* tls_ = nullptr;
    std::string buffer_;
    bool secure_ = false;
};

bool PortOpen(const std::string& ip, uint16_t port) {
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    if (inet_pton(AF_INET, ip.c_str(), &address.sin_addr) != 1) {
        return false;
    }
    int sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock < 0) {
        return false;
    }
    int flags = fcntl(sock, F_GETFL, 0);
    fcntl(sock, F_SETFL, flags | O_NONBLOCK);
    bool open = connect(sock, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0;
    if (!open && errno == EINPROGRESS) {
        fd_set writable;
        FD_ZERO(&writable);
        FD_SET(sock, &writable);
        timeval timeout{kConnectTimeoutMs / 1000, (kConnectTimeoutMs % 1000) * 1000};
        if (select(sock + 1, nullptr, &writable, nullptr, &timeout) == 1) {
            int error = 0;
            socklen_t size = sizeof(error);
            getsockopt(sock, SOL_SOCKET, SO_ERROR, &error, &size);
            open = error == 0;
        }
    }
    close(sock);
    return open;
}

struct JsonDeleter {
    void operator()(cJSON* json) const { cJSON_Delete(json); }
};
using Json = std::unique_ptr<cJSON, JsonDeleter>;

std::string StringField(const cJSON* json, const char* name) {
    const cJSON* item = cJSON_GetObjectItem(json, name);
    return cJSON_IsString(item) ? item->valuestring : "";
}

class Session {
public:
    // Connects over TLS with the certificate pin saved at pairing. Pairing needs TLS, so the
    // TV's key never travels in the clear; plain ws remains only for a TV paired before that.
    bool Open(const std::string& ip, const std::string& pin, bool pairing, std::string* error) {
        if ((!pin.empty() || pairing) && link_.Open(ip, true, pin)) {
            return true;
        }
        if (!pin.empty()) {
            *error = !seen_pin.empty() && seen_pin != pin
                         ? "the TV's certificate changed; pair it again with self.tv.setup"
                         : "the TV did not answer: it may be off";
            return false;
        }
        if (pairing) {
            if (PortOpen(ip, webos::kSecurePort)) {
                *error = "the TV's encrypted port answered but the TLS handshake failed";
            } else if (PortOpen(ip, webos::kPlainPort)) {
                *error =
                    "the TV has no encrypted port, and the belly does not pair without "
                    "encryption: update the TV's software and try again";
            } else {
                *error = "could not connect to the TV at " + ip;
            }
            return false;
        }
        if (!link_.Open(ip, false, "")) {
            *error = "the TV did not answer: it may be off";
            return false;
        }
        ESP_LOGW(TAG, "TV session without encryption: pair the TV again to use TLS");
        return true;
    }

    bool secure() const { return link_.secure(); }

    // `refused` tells a TV that answered, with no or with a prompt nobody accepted, apart from
    // one that never answered.
    bool Register(const std::string& key, int timeout_ms, std::string* new_key, std::string* error,
                  bool* refused = nullptr) {
        bool signed_manifest = !prefer_unsigned;
        bool retried = false;
        if (!link_.SendText(webos::RegisterMessage(key, signed_manifest))) {
            *error = "sending the registration failed";
            return false;
        }
        TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(timeout_ms);
        while (xTaskGetTickCount() < deadline) {
            int left = pdTICKS_TO_MS(deadline - xTaskGetTickCount());
            auto text = link_.ReadText(left);
            if (!text) {
                break;
            }
            Json message(cJSON_Parse(text->c_str()));
            if (!message) {
                continue;
            }
            std::string type = StringField(message.get(), "type");
            if (type == "registered") {
                const cJSON* payload = cJSON_GetObjectItem(message.get(), "payload");
                *new_key = StringField(payload, "client-key");
                return !new_key->empty() || !key.empty();
            }
            if (type == "error" && !retried) {
                ESP_LOGI(TAG, "The TV refused the %s manifest (%s); retrying %s",
                         signed_manifest ? "signed" : "unsigned",
                         StringField(message.get(), "error").c_str(),
                         signed_manifest ? "unsigned" : "signed");
                retried = true;
                signed_manifest = !signed_manifest;
                prefer_unsigned = !signed_manifest;
                if (!link_.SendText(webos::RegisterMessage(key, signed_manifest))) {
                    *error = "sending the registration failed";
                    return false;
                }
                continue;
            }
            if (type == "error") {
                *error = "the TV refused: " + StringField(message.get(), "error");
                if (refused != nullptr) {
                    *refused = true;
                }
                return false;
            }
            if (type == "response") {
                ESP_LOGI(TAG, "Waiting for the owner to accept on the TV");
                if (refused != nullptr) {
                    *refused = true;
                }
            }
        }
        *error = "the TV did not confirm the pairing in time";
        return false;
    }

    Json Request(const char* uri, const std::string& payload, std::string* error) {
        std::string id = "req_" + std::to_string(next_id_++);
        if (!link_.SendText(webos::RequestMessage(id, uri, payload))) {
            *error = "sending to the TV failed";
            return nullptr;
        }
        while (true) {
            auto text = link_.ReadText(kReadTimeoutMs);
            if (!text) {
                *error = "the TV did not answer";
                return nullptr;
            }
            Json message(cJSON_Parse(text->c_str()));
            if (!message || StringField(message.get(), "id") != id) {
                continue;
            }
            if (StringField(message.get(), "type") == "error") {
                *error = "the TV refused " + std::string(uri) + ": " +
                         StringField(message.get(), "error");
                return nullptr;
            }
            cJSON* payload_item = cJSON_DetachItemFromObject(message.get(), "payload");
            Json result(payload_item ? payload_item : cJSON_CreateObject());
            const cJSON* ok = cJSON_GetObjectItem(result.get(), "returnValue");
            if (cJSON_IsFalse(ok)) {
                *error = "the TV refused " + std::string(uri) + ": " +
                         StringField(result.get(), "errorText");
                return nullptr;
            }
            return result;
        }
    }

private:
    Link link_;
    int next_id_ = 1;
};

// Returns the job's id, or 0 when the queue is full.
uint32_t Enqueue(Job job) {
    uint32_t id;
    {
        std::lock_guard<std::mutex> lock(shared.mutex);
        if (shared.jobs.size() >= kMaxJobs) {
            return 0;
        }
        id = ++shared.last_job;
        if (id == 0) {
            id = ++shared.last_job;
        }
        job.id = id;
        shared.jobs.push_back(std::move(job));
    }
    xTaskNotifyGive(task);
    return id;
}

// With shared.mutex held.
void RecordOutcomeLocked(uint32_t job, const std::string& error) {
    shared.outcomes.Record(job, error);
}

std::optional<Job> NextJob() {
    std::lock_guard<std::mutex> lock(shared.mutex);
    if (shared.jobs.empty()) {
        return std::nullopt;
    }
    Job job = std::move(shared.jobs.front());
    shared.jobs.pop_front();
    shared.running_job = job.id;
    return job;
}

void FinishJob(const Job& job, const std::string& error) {
    std::lock_guard<std::mutex> lock(shared.mutex);
    shared.running_job = 0;
    if (job.kind == JobKind::kCommand) {
        RecordOutcomeLocked(job.id, error);
    }
}

void SetError(const std::string& error) {
    if (!error.empty()) {
        ESP_LOGW(TAG, "%s", error.c_str());
    }
    std::lock_guard<std::mutex> lock(shared.mutex);
    shared.last_error = error;
}

void SaveSettings() {
    std::string usn, name, ip, key, pin, macs;
    {
        std::lock_guard<std::mutex> lock(shared.mutex);
        usn = shared.usn;
        name = shared.name;
        ip = shared.ip;
        key = shared.key;
        pin = shared.pin;
        macs = shared.macs;
    }
    Settings settings(kSettingsNamespace, true);
    if (key.empty()) {
        settings.EraseAll();
        return;
    }
    settings.SetString("usn", usn);
    settings.SetString("name", name);
    settings.SetString("ip", ip);
    settings.SetString("key", key);
    settings.SetString("pin", pin);
    settings.SetString("macs", macs);
}

std::vector<Tv> Discover() {
    std::vector<Tv> found;
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        return found;
    }
    timeval timeout{0, 250 * 1000};
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(webos::kSsdpPort);
    inet_pton(AF_INET, webos::kSsdpAddress, &to.sin_addr);
    std::string search = webos::SsdpSearch();
    for (int i = 0; i < 2; i++) {
        sendto(sock, search.data(), search.size(), 0, reinterpret_cast<sockaddr*>(&to), sizeof(to));
    }
    TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(kSsdpListenMs);
    char buffer[1024];
    while (xTaskGetTickCount() < deadline && found.size() < kMaxCandidates) {
        int length = recv(sock, buffer, sizeof(buffer), 0);
        if (length <= 0) {
            continue;
        }
        auto tv = webos::ParseSsdpReply(std::string_view(buffer, length));
        if (tv && std::none_of(found.begin(), found.end(),
                               [&](const Tv& other) { return other.usn == tv->usn; })) {
            found.push_back(*tv);
        }
    }
    close(sock);
    return found;
}

void RunDiscover() {
    auto found = Discover();
    bool moved = false;
    {
        std::lock_guard<std::mutex> lock(shared.mutex);
        shared.candidates = found;
        for (const auto& tv : found) {
            if (!shared.usn.empty() && tv.usn == shared.usn && tv.ip != shared.ip) {
                shared.ip = tv.ip;
                moved = true;
            }
        }
    }
    ESP_LOGI(TAG, "%u LG webOS TV(s) on the network", (unsigned)found.size());
    if (moved) {
        SaveSettings();
    }
}

std::vector<Choice> ParseChoices(const cJSON* list, const char* label_field) {
    std::vector<Choice> choices;
    const cJSON* item;
    cJSON_ArrayForEach (item, list) {
        if (choices.size() >= kMaxChoices) {
            break;
        }
        Choice choice{StringField(item, "id"), StringField(item, label_field)};
        if (!choice.id.empty()) {
            choices.push_back(std::move(choice));
        }
    }
    return choices;
}

void ReadVolume(const cJSON* payload, int* volume, bool* muted) {
    const cJSON* status = cJSON_GetObjectItem(payload, "volumeStatus");
    const cJSON* source = cJSON_IsObject(status) ? status : payload;
    const cJSON* level = cJSON_GetObjectItem(source, "volume");
    if (cJSON_IsNumber(level)) {
        *volume = level->valueint;
    }
    for (const char* name : {"muteStatus", "muted", "mute"}) {
        const cJSON* mute = cJSON_GetObjectItem(source, name);
        if (cJSON_IsBool(mute)) {
            *muted = cJSON_IsTrue(mute);
            break;
        }
    }
}

void RefreshState(Session& session, bool lists) {
    std::string error;
    std::string power;
    int volume = -1;
    bool muted = false;
    std::string app;
    if (Json state = session.Request("com.webos.service.tvpower/power/getPowerState", "", &error)) {
        power = StringField(state.get(), "state");
    }
    if (Json audio = session.Request("audio/getVolume", "", &error)) {
        ReadVolume(audio.get(), &volume, &muted);
    }
    if (Json current =
            session.Request("com.webos.applicationManager/getForegroundAppInfo", "", &error)) {
        app = StringField(current.get(), "appId");
    }
    std::vector<Choice> apps;
    std::vector<Choice> inputs;
    if (lists) {
        if (Json points =
                session.Request("com.webos.applicationManager/listLaunchPoints", "", &error)) {
            apps = ParseChoices(cJSON_GetObjectItem(points.get(), "launchPoints"), "title");
        }
        if (Json devices = session.Request("tv/getExternalInputList", "", &error)) {
            inputs = ParseChoices(cJSON_GetObjectItem(devices.get(), "devices"), "label");
        }
    }
    std::lock_guard<std::mutex> lock(shared.mutex);
    shared.reads++;
    shared.reachable = true;
    shared.power = power.empty() ? "on" : power;
    shared.volume = volume;
    shared.muted = muted;
    shared.app = app;
    if (!apps.empty()) {
        shared.apps = std::move(apps);
    }
    if (!inputs.empty()) {
        shared.inputs = std::move(inputs);
    }
}

std::string ReadMacs(Session& session) {
    std::string error;
    Json info = session.Request("com.webos.service.connectionmanager/getinfo", "", &error);
    std::string macs;
    for (const char* interface : {"wiredInfo", "wifiInfo"}) {
        const cJSON* entry = info ? cJSON_GetObjectItem(info.get(), interface) : nullptr;
        std::string mac = StringField(entry, "macAddress");
        if (webos::ParseMac(mac)) {
            macs += (macs.empty() ? "" : ",") + mac;
        }
    }
    return macs;
}

void RunPair(const Tv& tv) {
    {
        std::lock_guard<std::mutex> lock(shared.mutex);
        shared.pairing = true;
    }
    Session session;
    std::string error;
    std::string key;
    if (session.Open(tv.ip, "", true, &error) &&
        session.Register("", kPairTimeoutMs, &key, &error)) {
        std::string macs = ReadMacs(session);
        {
            std::lock_guard<std::mutex> lock(shared.mutex);
            shared.usn = tv.usn;
            shared.name = tv.name;
            shared.ip = tv.ip;
            shared.key = key;
            shared.pin = session.secure() ? seen_pin : "";
            shared.macs = macs;
        }
        SaveSettings();
        RefreshState(session, true);
        ESP_LOGI(TAG, "Paired with %s (%s), wake MACs: %s", tv.name.c_str(), tv.ip.c_str(),
                 macs.empty() ? "none" : macs.c_str());
    }
    {
        std::lock_guard<std::mutex> lock(shared.mutex);
        shared.pairing = false;
    }
    SetError(error);
}

void SendWake() {
    std::string macs;
    {
        std::lock_guard<std::mutex> lock(shared.mutex);
        macs = shared.macs;
    }
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        SetError("could not open a socket for Wake-on-LAN");
        return;
    }
    int broadcast = 1;
    setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &broadcast, sizeof(broadcast));
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(webos::kWakePort);
    to.sin_addr.s_addr = htonl(INADDR_BROADCAST);
    int sent = 0;
    for (int round = 0; round < 3; round++) {
        size_t start = 0;
        while (start <= macs.size()) {
            size_t end = macs.find(',', start);
            if (end == std::string::npos) {
                end = macs.size();
            }
            if (auto mac = webos::ParseMac(std::string_view(macs).substr(start, end - start))) {
                auto packet = webos::MagicPacket(*mac);
                if (sendto(sock, packet.data(), packet.size(), 0, reinterpret_cast<sockaddr*>(&to),
                           sizeof(to)) == static_cast<int>(packet.size())) {
                    sent++;
                }
            }
            start = end + 1;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    close(sock);
    SetError(sent > 0 ? "" : "no Wake-on-LAN packet could be sent");
}

bool OpenPaired(Session& session, std::string* error) {
    std::string ip;
    std::string pin;
    std::string key;
    {
        std::lock_guard<std::mutex> lock(shared.mutex);
        ip = shared.ip;
        pin = shared.pin;
        key = shared.key;
    }
    if (key.empty()) {
        return false;
    }
    if (!session.Open(ip, pin, false, error)) {
        std::lock_guard<std::mutex> lock(shared.mutex);
        shared.reachable = false;
        shared.power = "off or unreachable";
        return false;
    }
    std::string new_key;
    bool refused = false;
    if (!session.Register(key, kReadTimeoutMs, &new_key, error, &refused)) {
        if (refused) {
            *error = "the TV did not accept the saved pairing (" + *error +
                     "); pair it again with self.tv.setup";
            return false;
        }
        // In standby, or while it starts, the TV takes the connection but never registers it.
        std::lock_guard<std::mutex> lock(shared.mutex);
        shared.reachable = false;
        shared.power = "off or unreachable";
        *error = "the TV did not answer: it is off or still starting";
        return false;
    }
    if (!new_key.empty() && new_key != key) {
        {
            std::lock_guard<std::mutex> lock(shared.mutex);
            shared.key = new_key;
        }
        SaveSettings();
    }
    return true;
}

std::string ChoiceId(const std::vector<Choice>& choices, const std::string& wanted) {
    auto id = webos::MatchChoice(choices, wanted);
    return id ? *id : "";
}

struct HttpReply {
    int status;
    std::string body;
};

// One HTTP call for the YouTube path. `step` names it in errors, which never carry the URL or
// the body, since both can hold the screen id or the lounge token.
std::optional<HttpReply> Send(const char* step, const char* method, const std::string& url,
                              std::optional<std::string> body, bool dial, std::string* error) {
    auto network = Board::GetInstance().GetNetwork();
    auto http = network ? network->CreateHttp(kHttpId) : nullptr;
    if (!http) {
        *error = "no network for the YouTube " + std::string(step);
        return std::nullopt;
    }
    http->SetTimeout(dial ? kDialTimeoutMs : kLoungeTimeoutMs);
    if (dial) {
        http->SetHeader("Origin", lounge::kDialOrigin);
    }
    if (body) {
        http->SetHeader("Content-Type", dial ? "text/plain" : "application/x-www-form-urlencoded");
        http->SetContent(std::move(*body));
    }
    if (!http->Open(method, url)) {
        *error = "the YouTube " + std::string(step) + " request could not connect";
        return std::nullopt;
    }
    auto status = http->GetStatusCode();
    if (!status) {
        http->Close();
        *error = "the YouTube " + std::string(step) + " request got no answer";
        return std::nullopt;
    }
    auto reply = ReadBounded(*http, kMaxHttpReply);
    http->Close();
    if (!reply) {
        *error = "the YouTube " + std::string(step) + " answer was too large";
        return std::nullopt;
    }
    return HttpReply{*status, std::move(*reply)};
}

// The screen id of the TV's YouTube app; "" while the app is not running.
std::string DialScreenId(const std::string& dial_url, std::string* state, std::string* error) {
    auto reply = Send("DIAL", "GET", dial_url, std::nullopt, true, error);
    if (!reply) {
        return "";
    }
    auto app = reply->status == 200 ? lounge::ParseDialApp(reply->body) : std::nullopt;
    if (!app) {
        *error = "the TV's DIAL server answered HTTP " + std::to_string(reply->status);
        return "";
    }
    *state = app->state;
    return app->screen_id;
}

// Starts the TV's YouTube app through DIAL, or through SSAP when DIAL refuses.
bool LaunchYouTube(const std::string& dial_url, std::string* error) {
    auto reply = Send("DIAL launch", "POST", dial_url, std::string(), true, error);
    if (reply && (reply->status == 200 || reply->status == 201)) {
        return true;
    }
    std::string reason = reply ? "HTTP " + std::to_string(reply->status) : *error;
    ESP_LOGW(TAG, "DIAL launch failed (%s); launching YouTube over SSAP", reason.c_str());
    error->clear();
    std::string app;
    {
        std::lock_guard<std::mutex> lock(shared.mutex);
        app = ChoiceId(shared.apps, "YouTube");
    }
    Session session;
    if (!OpenPaired(session, error)) {
        *error = error->empty() ? "the TV is not paired" : *error;
        return false;
    }
    session.Request("system.launcher/launch",
                    "{\"id\":" + webos::JsonString(app.empty() ? webos::kYouTubeAppId : app) + "}",
                    error);
    return error->empty();
}

// A random remote-control id, new on every boot.
const std::string& DeviceId() {
    static std::string id;
    if (id.empty()) {
        char text[37];
        uint32_t parts[4] = {esp_random(), esp_random(), esp_random(), esp_random()};
        std::snprintf(
            text, sizeof(text), "%08lx-%04lx-4%03lx-a%03lx-%04lx%08lx",
            static_cast<unsigned long>(parts[0]), static_cast<unsigned long>(parts[1] >> 16),
            static_cast<unsigned long>(parts[1] & 0x0FFF),
            static_cast<unsigned long>(parts[2] >> 20),
            static_cast<unsigned long>(parts[2] & 0xFFFF), static_cast<unsigned long>(parts[3]));
        id = text;
    }
    return id;
}

// Opens a remote-control session with the TV's YouTube app, the way the phone's cast button
// does: the TV's DIAL server names the app's screen, and YouTube's Lounge API connects to it.
// With `launch`, a closed app is started first; without it, a closed app returns false with no
// error.
bool OpenLounge(bool launch, std::string* token_out, lounge::BindSession* session_out,
                std::string* error) {
    int64_t start = esp_timer_get_time();
    auto elapsed = [start] { return static_cast<int>((esp_timer_get_time() - start) / 1000); };
    std::string ip;
    {
        std::lock_guard<std::mutex> lock(shared.mutex);
        ip = shared.ip;
    }
    std::string dial_url = lounge::DialAppUrl(ip);
    std::string state;
    std::string screen = DialScreenId(dial_url, &state, error);
    ESP_LOGI(TAG, "YouTube DIAL: %s, screen %s (%d ms)", state.empty() ? "?" : state.c_str(),
             screen.empty() ? "missing" : "found", elapsed());
    if (screen.empty() && !launch) {
        return false;
    }
    if (screen.empty()) {
        error->clear();
        if (!LaunchYouTube(dial_url, error)) {
            return false;
        }
        ESP_LOGI(TAG, "YouTube launched (%d ms)", elapsed());
        for (int waited = 0; screen.empty() && waited < kScreenWaitMs; waited += kPollMs) {
            vTaskDelay(pdMS_TO_TICKS(kPollMs));
            error->clear();
            screen = DialScreenId(dial_url, &state, error);
        }
        if (screen.empty()) {
            *error = "the TV's YouTube app named no screen after the launch";
            return false;
        }
        ESP_LOGI(TAG, "YouTube screen found (%d ms)", elapsed());
    }
    error->clear();
    auto token_reply =
        Send("token", "POST", lounge::kTokenUrl, lounge::TokenBody(screen), false, error);
    std::string token = token_reply && token_reply->status == 200
                            ? lounge::ParseLoungeToken(token_reply->body)
                            : "";
    if (token.empty()) {
        if (token_reply) {
            *error =
                "YouTube gave no lounge token (HTTP " + std::to_string(token_reply->status) + ")";
        }
        return false;
    }
    ESP_LOGI(TAG, "YouTube lounge token (%d ms)", elapsed());
    bool online = false;
    for (int waited = 0;; waited += kPollMs) {
        auto reply = Send("availability", "POST", lounge::kAvailabilityUrl,
                          lounge::AvailabilityBody(token), false, error);
        online = reply && reply->status == 200 && lounge::IsScreenOnline(reply->body);
        if (online || waited >= kOnlineWaitMs) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(kPollMs));
    }
    ESP_LOGI(TAG, "YouTube screen %s (%d ms)", online ? "online" : "not online", elapsed());
    error->clear();
    auto connect = Send("connect", "POST", lounge::kConnectUrl,
                        lounge::ConnectBody(token, DeviceId(), kLoungeName), false, error);
    auto session =
        connect && connect->status == 200 ? lounge::ParseBindSession(connect->body) : std::nullopt;
    if (!session) {
        if (connect) {
            *error = "YouTube refused the remote-control session (HTTP " +
                     std::to_string(connect->status) + ")";
        }
        return false;
    }
    ESP_LOGI(TAG, "YouTube connected (%d ms)", elapsed());
    *token_out = std::move(token);
    *session_out = std::move(*session);
    return true;
}

#ifdef CONFIG_NARSIL_HEAD_LINK
void StartMusic(const std::string& video_id, const std::string& token,
                const lounge::BindSession& session, bool cast);
void StopMusic();
#endif

// A second request to play the video just cast (the server asked twice, or Claude retried) is
// answered as done: casting again would restart the song.
constexpr int64_t kRecastGuardMs = 10000;
// Read and written only by the TV task.
std::string last_cast_id;
int64_t last_cast_ms = 0;

// Plays the video the way the phone's cast button does (see OpenLounge).
void PlayYouTube(const Command& command, std::string* error) {
    int64_t start = esp_timer_get_time();
    if (!last_cast_id.empty() && last_cast_id == command.value &&
        start / 1000 - last_cast_ms < kRecastGuardMs) {
        // The video is already playing, but a new request may have armed lyrics for it: join the
        // session again so they follow it, and skip only the cast.
        ESP_LOGI(TAG, "YouTube video already cast moments ago: not casting it again");
#ifdef CONFIG_NARSIL_HEAD_LINK
        std::string token;
        lounge::BindSession session;
        if (!OpenLounge(false, &token, &session, error)) {
            if (error->empty()) {
                *error = "YouTube is not open on the TV";
            }
            return;
        }
        StartMusic(command.value, token, session, false);
#endif
        return;
    }
    std::string token;
    lounge::BindSession session;
    if (!OpenLounge(true, &token, &session, error)) {
        return;
    }
    auto play = Send("setPlaylist", "POST", lounge::CommandUrl(token, session, kLoungeName),
                     lounge::SetPlaylistBody(command.value), false, error);
    if (!play) {
        return;
    }
    ESP_LOGI(TAG, "YouTube setPlaylist HTTP %d (%d ms)", play->status,
             static_cast<int>((esp_timer_get_time() - start) / 1000));
    if (play->status != 200) {
        *error = "YouTube refused the video (HTTP " + std::to_string(play->status) + ")";
        return;
    }
    last_cast_id = command.value;
    last_cast_ms = esp_timer_get_time() / 1000;
#ifdef CONFIG_NARSIL_HEAD_LINK
    StartMusic(command.value, token, session, true);
#endif
}

// Stops the video on the TV's YouTube app; nothing to do when the app is closed.
void StopYouTube(std::string* error) {
    last_cast_id.clear();
#ifdef CONFIG_NARSIL_HEAD_LINK
    StopMusic();
#endif
    std::string token;
    lounge::BindSession session;
    if (!OpenLounge(false, &token, &session, error)) {
        return;
    }
    auto stop = Send("stopVideo", "POST", lounge::CommandUrl(token, session, kLoungeName),
                     lounge::CommandBody("stopVideo", 0), false, error);
    if (stop) {
        ESP_LOGI(TAG, "YouTube stopVideo HTTP %d", stop->status);
        if (stop->status != 200) {
            *error =
                "YouTube refused to stop the video (HTTP " + std::to_string(stop->status) + ")";
        }
    }
}

#ifdef CONFIG_NARSIL_HEAD_LINK
// Music mode: while a song with lyrics plays, the belly keeps the Lounge session that cast it,
// follows its events and shows the line being sung on the head. Two tasks run per song: one
// blocks on the event stream (a long poll), the other updates the head every 100 ms. The TV task
// asks for the position every few seconds while the song plays or has not started yet, so
// neither of them waits for a request.
constexpr int kPollReadTimeoutMs = 30000;
constexpr int kMaxPollFailures = 5;
constexpr int64_t kAskEveryMs = 5000;
constexpr int64_t kAskTimeoutMs = 10000;
constexpr TickType_t kLyricsTick = pdMS_TO_TICKS(100);
// After a new video starts, how long to wait for its length before giving up on its lyrics.
constexpr int64_t kDurationWaitMs = 10000;
// After a video's lyrics ended or were not found, how long the TV is still asked what plays, so
// an autoplay that sent no event is noticed.
constexpr int64_t kIdleAskMs = 20000;
// How long a DIAL check of whether YouTube closed may stay queued before the head drops the note.
constexpr int64_t kClosedCheckMs = 30000;
constexpr int kLookupTimeoutMs = 10000;
constexpr uint32_t kLookupStack = 10240;

// Following: while YouTube stays open after a play_song, each new video gets its lyrics found
// by the belly alone, with no server or websocket, so it works after the owner said goodbye.
enum class FollowPhase {
    kShowing,       // lyrics armed for the video (or the song that was cast)
    kWaitDuration,  // a new video: waiting for the TV to tell its length
    kLooking,       // the lookup task runs
    kIdle,          // no lyrics for the video; waiting for the next one
};

struct Follow {
    bool on = false;
    FollowPhase phase = FollowPhase::kShowing;
    std::string video_id;
    double duration_s = -1;
    int64_t since_ms = 0;
    // Counts the new videos: a lookup for an older one arms nothing.
    uint32_t lookup = 0;
    // The armed lyrics came from a lookup, so the head keeps the note until the song syncs.
    bool from_lookup = false;
};

// A rejoin of the Lounge session, as the poll task (which waits) and the TV task (which joins)
// agree on it.
enum class Rejoin { kNone, kPending, kJoined, kClosed, kFailed };

// A nowPlaying with no video: whether YouTube closed is asked of the TV's DIAL server.
enum class ClosedCheck { kNone, kWanted, kQueued };

struct Music {
    std::mutex mutex;
    lyrics::Session session;
    std::string token;
    lounge::BindSession bind;
    int rid = 1;
    int ofs = 1;
    bool ask_queued = false;
    bool asking = false;
    int64_t asked_ms = 0;
    // Ask where the video is as soon as possible, whatever the song is doing.
    bool resync = false;
    uint32_t generation = 0;
    Http* poll = nullptr;
    Follow follow;
    // The session is gone: an ask learned it, and the poll task must rejoin.
    bool lost = false;
    // The poll task is rejoining; the head shows the note meanwhile.
    bool rejoining = false;
    Rejoin rejoin = Rejoin::kNone;
    // The session showed the TV's screen since the last rejoin: only then the backoff restarts.
    bool healthy = false;
    track::RejoinBudget rejoin_budget;
    ClosedCheck closed_check = ClosedCheck::kNone;
    int64_t closed_ms = 0;
    // The TV said YouTube is open although it reports no video (its home screen): the head shows
    // Anduril, and no further check runs until a video is seen again.
    bool open_no_video = false;
};

Music music;

int64_t NowMs() { return esp_timer_get_time() / 1000; }

uint32_t FreeInternalRam() {
    return static_cast<uint32_t>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
}

double TimeField(const std::string& data, const char* key) {
    std::string text = lounge::EventField(data, key);
    char* end = nullptr;
    double value = text.empty() ? -1 : std::strtod(text.c_str(), &end);
    return end != nullptr && *end == '\0' && value >= 0 && value < lyrics::kMaxMs / 1000.0 ? value
                                                                                           : -1;
}

int StateField(const std::string& data) {
    std::string text = lounge::EventField(data, "state");
    char* end = nullptr;
    long value = text.empty() ? lyrics::kUnstarted : std::strtol(text.c_str(), &end, 10);
    return end == nullptr || *end == '\0' ? static_cast<int>(value) : lyrics::kUnstarted;
}

// With music.mutex held: stops this song's tasks, which notice the new generation, and wakes
// the poll from its read. It also ends the following and any lookup in flight.
void StopTasksLocked() {
    music.generation++;
    music.ask_queued = false;
    music.asking = false;
    music.resync = false;
    music.lost = false;
    music.rejoining = false;
    music.rejoin = Rejoin::kNone;
    music.closed_check = ClosedCheck::kNone;
    music.open_no_video = false;
    music.follow = Follow();
    if (music.poll != nullptr) {
        music.poll->Close();
    }
}

// With music.mutex held: the TV told the length of the video being looked up (0 means unknown).
void NoteDurationLocked(double seconds) {
    if (music.follow.on && music.follow.phase == FollowPhase::kWaitDuration && seconds > 0) {
        music.follow.duration_s = seconds;
    }
}

// With music.mutex held: YouTube moved to another video. The old song ends, the head shows the
// note and the lyrics of the new video are looked up once its length is known.
void NewVideoLocked(const std::string& video_id, double duration_s, int64_t now) {
    music.session.Off();
    Follow& follow = music.follow;
    follow.phase = FollowPhase::kWaitDuration;
    follow.video_id = video_id;
    follow.duration_s = -1;
    follow.since_ms = now;
    follow.lookup++;
    follow.from_lookup = false;
    NoteDurationLocked(duration_s);
    ESP_LOGI(TAG, "YouTube moved to another video: looking for its lyrics");
    HeadLinkShowLyrics(HeadLyricsView::kNote, "");
}

// With music.mutex held: whether the event ended the following or started a new video, in which
// case the session must not see it.
bool KnownVideoState(int state) {
    return state == lyrics::kUnstarted || state == lyrics::kEnded || state == lyrics::kPlaying ||
           state == lyrics::kPaused || state == lyrics::kBuffering || state == lyrics::kCued;
}

bool FollowEventLocked(track::Source source, const std::string& video_id, bool polled,
                       double current_s, double duration_s, int state, int64_t now) {
    if (!music.follow.on) {
        return false;
    }
    if (!video_id.empty()) {
        music.open_no_video = false;
    }
    bool pending = music.session.armed() && !music.session.started();
    switch (
        track::ClassifyMove(source, video_id, music.follow.video_id, polled, current_s, pending)) {
        case track::Move::kMaybeClosed:
            // YouTube also says "no video" between two videos: the TV's DIAL state decides.
            if (track::ClosedCheckDue(music.open_no_video) &&
                music.closed_check == ClosedCheck::kNone) {
                ESP_LOGI(TAG, "YouTube reports no video: checking whether it closed");
                music.closed_check = ClosedCheck::kWanted;
                HeadLinkShowLyrics(HeadLyricsView::kNote, "");
            }
            return true;
        case track::Move::kNewVideo:
            // An unknown state is an ad, whose id is not a video to look up.
            if (!webos::IsYouTubeVideoId(video_id) ||
                (source == track::Source::kNowPlaying && !KnownVideoState(state))) {
                return false;
            }
            NewVideoLocked(video_id, duration_s, now);
            return true;
        default:
            if (video_id == music.follow.video_id) {
                NoteDurationLocked(duration_s);
            }
            return false;
    }
}

void ApplyEventLocked(const lounge::Event& event, int64_t now) {
    music.bind.aid = std::to_string(event.id);
    if (track::ShowsScreen(event.name)) {
        music.healthy = true;
    }
    const std::string& data = event.data;
    if (event.name == "nowPlaying") {
        std::string id = lounge::EventField(data, "videoId");
        int state = StateField(data);
        double current = TimeField(data, "currentTime");
        bool polled = music.asking;
        music.asking = false;
        if (FollowEventLocked(track::Source::kNowPlaying, id, polled, current,
                              TimeField(data, "duration"), state, now)) {
            return;
        }
        if (polled) {
            music.session.OnPolledNowPlaying(id, state, current, music.asked_ms, now);
        } else {
            music.session.OnNowPlaying(id, state, current, now);
        }
    } else if (event.name == "onStateChange") {
        int state = StateField(data);
        if (state == lyrics::kPlaying) {
            NoteDurationLocked(TimeField(data, "duration"));
        }
        music.session.OnState(state, TimeField(data, "currentTime"), now);
    } else if (event.name == "playlistModified") {
        std::string id = lounge::EventField(data, "videoId");
        if (FollowEventLocked(track::Source::kPlaylist, id, false, -1, -1, lyrics::kUnstarted,
                              now)) {
            return;
        }
        music.session.OnPlaylist(id);
    } else if (event.name == "adPlaying") {
        music.session.OnAd(true, now);
    }
}

// Ends the lyrics of this generation: the events are lost for good.
void EndLyricsLost(uint32_t generation) {
    std::lock_guard<std::mutex> lock(music.mutex);
    if (music.generation == generation) {
        ESP_LOGW(TAG, "YouTube events lost (free internal RAM %u bytes): lyrics off",
                 static_cast<unsigned>(FreeInternalRam()));
        music.session.Off();
        StopTasksLocked();
        HeadLinkShowLyrics(HeadLyricsView::kOff, "");
    }
}

// Sleeps for `ms`; false as soon as this generation was stopped or replaced.
bool SleepWhileCurrent(uint32_t generation, int64_t ms) {
    constexpr int64_t kStepMs = 250;
    for (int64_t slept = 0; slept < ms; slept += kStepMs) {
        {
            std::lock_guard<std::mutex> lock(music.mutex);
            if (music.generation != generation) {
                return false;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(std::min(kStepMs, ms - slept)));
    }
    std::lock_guard<std::mutex> lock(music.mutex);
    return music.generation == generation;
}

// How long a queued rejoin may take before it counts as failed: the TV task may be busy with a
// command, and a rejoin has up to four requests of its own.
constexpr int64_t kRejoinWaitMs = 90000;

// Waits for the TV task's answer to the rejoin just queued. kNone means the generation was
// stopped or replaced meanwhile; a late answer after the timeout is dropped by the TV task.
Rejoin WaitForRejoin(uint32_t generation) {
    constexpr int64_t kStepMs = 200;
    for (int64_t waited = 0; waited <= kRejoinWaitMs; waited += kStepMs) {
        {
            std::lock_guard<std::mutex> lock(music.mutex);
            if (music.generation != generation) {
                return Rejoin::kNone;
            }
            if (music.rejoin != Rejoin::kPending) {
                Rejoin result = music.rejoin;
                music.rejoin = Rejoin::kNone;
                return result;
            }
            // A job queued before the network dropped is dropped with it and never answers.
            if (!NarsilNetworkReady()) {
                music.rejoin = Rejoin::kNone;
                return Rejoin::kFailed;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(kStepMs));
    }
    std::lock_guard<std::mutex> lock(music.mutex);
    if (music.generation != generation) {
        return Rejoin::kNone;
    }
    music.rejoin = Rejoin::kNone;
    return Rejoin::kFailed;
}

// The poll task's answer to a lost Lounge session: it waits, has the TV task join the session
// again, and repeats on the backoff schedule while the lyrics stay armed and the head shows the
// note. True when polling can resume; false when the lyrics ended or this generation did.
bool RejoinLounge(uint32_t generation, int* attempt) {
    {
        std::lock_guard<std::mutex> lock(music.mutex);
        if (music.generation != generation) {
            return false;
        }
        music.lost = false;
        music.rejoining = true;
        if (music.healthy) {
            *attempt = 0;
        }
        music.healthy = false;
        HeadLinkShowLyrics(HeadLyricsView::kNote, "");
    }
    while (true) {
        int delay_ms = track::RejoinDelayMs(*attempt);
        if (delay_ms < 0) {
            EndLyricsLost(generation);
            return false;
        }
        ESP_LOGW(TAG,
                 "YouTube session lost: rejoining in %d s (attempt %d, free internal RAM %u bytes)",
                 delay_ms / 1000, *attempt + 1, static_cast<unsigned>(FreeInternalRam()));
        ++*attempt;
        if (!SleepWhileCurrent(generation, delay_ms)) {
            return false;
        }
        {
            std::lock_guard<std::mutex> lock(music.mutex);
            if (music.generation != generation) {
                return false;
            }
            music.rejoin = Rejoin::kPending;
        }
        // The TV task drops its jobs while the network is down: that attempt has failed already.
        bool network = NarsilNetworkReady();
        if (network) {
            bool allowed;
            {
                std::lock_guard<std::mutex> lock(music.mutex);
                allowed = music.rejoin_budget.Take(NowMs());
            }
            if (!allowed) {
                ESP_LOGW(TAG, "YouTube rejoin limit reached (free internal RAM %u bytes)",
                         static_cast<unsigned>(FreeInternalRam()));
                EndLyricsLost(generation);
                return false;
            }
        }
        if (!network || !Enqueue(Job{JobKind::kMusicRejoin, {}, {}, generation})) {
            ESP_LOGW(TAG, "The network or the TV task is not ready: the YouTube rejoin failed");
            std::lock_guard<std::mutex> lock(music.mutex);
            if (music.generation == generation) {
                music.rejoin = Rejoin::kNone;
            }
            continue;
        }
        switch (WaitForRejoin(generation)) {
            case Rejoin::kJoined: {
                std::lock_guard<std::mutex> lock(music.mutex);
                if (music.generation != generation) {
                    return false;
                }
                music.rejoining = false;
                return true;
            }
            case Rejoin::kClosed: {
                std::lock_guard<std::mutex> lock(music.mutex);
                if (music.generation == generation) {
                    ESP_LOGI(TAG, "YouTube is not open on the TV any more: lyrics off");
                    music.session.Off();
                    StopTasksLocked();
                    HeadLinkShowLyrics(HeadLyricsView::kOff, "");
                }
                return false;
            }
            case Rejoin::kNone:
                return false;
            default:
                break;
        }
    }
}

void MusicPollTask(void* arg) {
    NarsilWaitForNetwork();
    const uint32_t generation = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(arg));
    lounge::EventStream stream;
    std::vector<char> buffer(1024);
    int failures = 0;
    int rejoins = 0;
    while (true) {
        std::string url;
        bool lost;
        {
            std::lock_guard<std::mutex> lock(music.mutex);
            if (music.generation != generation) {
                break;
            }
            url = lounge::PollUrl(music.token, music.bind, kLoungeName);
            lost = music.lost;
        }
        auto network = Board::GetInstance().GetNetwork();
        auto http = network && !lost ? network->CreateHttp(kHttpId) : nullptr;
        int status = -1;
        if (http) {
            http->SetTimeout(kPollReadTimeoutMs);
            if (http->Open("GET", url)) {
                auto code = http->GetStatusCode();
                status = code ? *code : -1;
            }
        }
        if (lost || status != 200) {
            if (!lost) {
                ESP_LOGW(TAG, "YouTube events: HTTP %d (free internal RAM %u bytes)", status,
                         static_cast<unsigned>(FreeInternalRam()));
            }
            if (http) {
                http->Close();
            }
            if (lost || track::EventsSessionLost(status)) {
                if (!RejoinLounge(generation, &rejoins)) {
                    break;
                }
                continue;
            }
            if (++failures >= kMaxPollFailures) {
                EndLyricsLost(generation);
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(2000));
            continue;
        }
        failures = 0;
        stream.Reset();
        bool stopped = false;
        {
            std::lock_guard<std::mutex> lock(music.mutex);
            stopped = music.generation != generation;
            if (!stopped) {
                music.poll = http.get();
            }
        }
        while (!stopped) {
            auto read = http->Read(buffer.data(), buffer.size());
            if (!read || *read <= 0) {
                break;
            }
            auto events = stream.Feed(std::string_view(buffer.data(), *read));
            std::lock_guard<std::mutex> lock(music.mutex);
            stopped = music.generation != generation;
            int64_t now = NowMs();
            for (size_t i = 0; !stopped && i < events.size(); i++) {
                ApplyEventLocked(events[i], now);
                stopped = music.generation != generation;
            }
        }
        {
            std::lock_guard<std::mutex> lock(music.mutex);
            if (music.poll == http.get()) {
                music.poll = nullptr;
            }
        }
        http->Close();
        if (stopped) {
            break;
        }
    }
    ESP_LOGI(TAG, "YouTube events: done");
    vTaskDelete(nullptr);
}

HeadLyricsView ViewFor(const lyrics::Shown& shown) {
    switch (shown.view) {
        case lyrics::View::kLine:
            return HeadLyricsView::kLine;
        case lyrics::View::kNote:
            return HeadLyricsView::kNote;
        default:
            return HeadLyricsView::kOff;
    }
}

// What one lookup is for: the video, its length and the generation and count it started in.
struct LookupJob {
    uint32_t generation;
    uint32_t lookup;
    std::string video_id;
    double duration_s;
};

void MusicLookupTask(void* arg);

// Starts the lookup task for a video whose length is known; false when it could not start.
bool StartLookup(const LookupJob& job) {
    auto* copy = new (std::nothrow) LookupJob(job);
    if (copy != nullptr &&
        xTaskCreate(MusicLookupTask, "yt_lookup", kLookupStack, copy, 2, nullptr) == pdPASS) {
        return true;
    }
    delete copy;
    return false;
}

void MusicLyricsTask(void* arg) {
    const uint32_t generation = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(arg));
    while (true) {
        int64_t now = NowMs();
        lyrics::Shown shown;
        bool ask = false;
        bool check_closed = false;
        std::optional<LookupJob> lookup;
        {
            std::lock_guard<std::mutex> lock(music.mutex);
            if (music.generation != generation) {
                break;
            }
            Follow& follow = music.follow;
            bool expired = music.session.ExpireIfNotStarted(now);
            if (expired) {
                ESP_LOGW(TAG, "The song did not start on the TV: lyrics dropped");
            }
            if (!music.session.armed()) {
                // A song that never started ends everything; lyrics found later for the next
                // video end only themselves.
                if (!follow.on || (expired && !follow.from_lookup)) {
                    if (!expired) {
                        ESP_LOGI(TAG, "Song over: the head shows Anduril again");
                    }
                    StopTasksLocked();
                    HeadLinkShowLyrics(HeadLyricsView::kOff, "");
                    break;
                }
                if (follow.phase == FollowPhase::kShowing) {
                    ESP_LOGI(TAG, "Song over: waiting for the next video");
                    follow.phase = FollowPhase::kIdle;
                    follow.since_ms = now;
                    follow.from_lookup = false;
                }
            }
            if (follow.on && follow.phase == FollowPhase::kWaitDuration) {
                if (follow.duration_s > 0) {
                    follow.phase = FollowPhase::kLooking;
                    lookup =
                        LookupJob{generation, follow.lookup, follow.video_id, follow.duration_s};
                } else if (now - follow.since_ms > kDurationWaitMs) {
                    ESP_LOGI(TAG, "The TV never told the video's length: no lyrics lookup");
                    follow.phase = FollowPhase::kIdle;
                    follow.since_ms = now;
                }
            }
            bool waiting = follow.on && (follow.phase == FollowPhase::kWaitDuration ||
                                         follow.phase == FollowPhase::kLooking);
            if (music.session.armed()) {
                shown = music.session.Show(now);
                if (follow.from_lookup && shown.view == lyrics::View::kFace) {
                    shown.view = lyrics::View::kNote;
                }
            } else if (waiting) {
                shown.view = lyrics::View::kNote;
            }
            if (music.closed_check == ClosedCheck::kQueued &&
                now - music.closed_ms > kClosedCheckMs) {
                music.closed_check = ClosedCheck::kNone;
            }
            if (music.rejoining || music.closed_check != ClosedCheck::kNone) {
                shown = lyrics::Shown();
                shown.view = lyrics::View::kNote;
            } else if (music.open_no_video) {
                shown = lyrics::Shown();
            }
            if (music.asking && now - music.asked_ms > kAskTimeoutMs) {
                music.asking = false;
            }
            bool wants_position =
                music.resync ||
                (music.session.armed()
                     ? (!music.session.started() || music.session.state() == lyrics::kPlaying)
                     : (follow.on && (follow.phase == FollowPhase::kWaitDuration ||
                                      (follow.phase == FollowPhase::kIdle &&
                                       now - follow.since_ms < kIdleAskMs))));
            if (!music.ask_queued && !music.asking && !music.rejoining && wants_position &&
                now - music.asked_ms >= kAskEveryMs) {
                music.ask_queued = true;
                music.resync = false;
                ask = true;
            }
            if (music.closed_check == ClosedCheck::kWanted) {
                music.closed_check = ClosedCheck::kQueued;
                music.closed_ms = now;
                check_closed = true;
            }
            HeadLinkShowLyrics(ViewFor(shown), shown.text, shown.next);
        }
        if (check_closed && !Enqueue(Job{JobKind::kMusicClosedCheck, {}, {}, generation})) {
            std::lock_guard<std::mutex> lock(music.mutex);
            if (music.generation == generation) {
                music.closed_check = ClosedCheck::kNone;
            }
        }
        if (lookup && !StartLookup(*lookup)) {
            ESP_LOGW(TAG, "Could not start the lyrics lookup");
            std::lock_guard<std::mutex> lock(music.mutex);
            if (music.generation == generation && music.follow.lookup == lookup->lookup) {
                music.follow.phase = FollowPhase::kIdle;
                music.follow.since_ms = NowMs();
            }
        }
        if (ask && !Enqueue(Job{JobKind::kMusicAsk, {}, {}})) {
            std::lock_guard<std::mutex> lock(music.mutex);
            music.ask_queued = false;
        }
        vTaskDelay(kLyricsTick);
    }
    vTaskDelete(nullptr);
}

// A reply body in PSRAM when the board has it: lyrics answers are larger than the internal RAM
// can spare. It is allocated once, at its cap, and freed with the object.
class Body {
public:
    explicit Body(size_t cap) {
        data_ = static_cast<char*>(heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (data_ == nullptr) {
            data_ = static_cast<char*>(heap_caps_malloc(cap, MALLOC_CAP_8BIT));
        }
        cap_ = data_ != nullptr ? cap : 0;
    }
    ~Body() { heap_caps_free(data_); }
    Body(const Body&) = delete;
    Body& operator=(const Body&) = delete;

    bool ok() const { return data_ != nullptr; }
    std::string_view view() const { return std::string_view(data_, size_); }

    // Reads the rest of the reply; false when it fails or does not fit.
    template <typename HttpT>
    bool Fill(HttpT& http) {
        while (true) {
            if (size_ == cap_) {
                char extra;
                auto more = http.Read(&extra, 1);
                return more && *more == 0;
            }
            auto read = http.Read(data_ + size_, cap_ - size_);
            if (!read) {
                return false;
            }
            if (*read <= 0) {
                return true;
            }
            size_ += static_cast<size_t>(*read);
        }
    }

private:
    char* data_ = nullptr;
    size_t size_ = 0;
    size_t cap_ = 0;
};

// One GET into `body`: the HTTP status, or -1 when the request failed or the body did not fit.
// A reply that is not 200 is not read.
int Fetch(const std::string& url, Body* body) {
    auto network = Board::GetInstance().GetNetwork();
    auto http = network ? network->CreateHttp(kHttpId) : nullptr;
    if (!http || !body->ok()) {
        return -1;
    }
    http->SetTimeout(kLookupTimeoutMs);
    http->SetHeader("User-Agent", track::kUserAgent);
    http->SetHeader("Accept", "application/json");
    if (!http->Open("GET", url)) {
        return -1;
    }
    auto status = http->GetStatusCode();
    int code = status ? *status : -1;
    bool fits = code != 200 || body->Fill(*http);
    http->Close();
    return fits ? code : -1;
}

// Whether the video is still the one being looked up; takes the lock itself.
bool LookupCurrent(const LookupJob& job) {
    std::lock_guard<std::mutex> lock(music.mutex);
    return music.generation == job.generation && music.follow.on &&
           music.follow.lookup == job.lookup && music.follow.phase == FollowPhase::kLooking;
}

// The lyric lines of a video: its title from oEmbed, then LRCLIB by artist and track, as the
// server's play_song does. Logs say how far it got, never a title, an artist or a lyric.
std::vector<lyrics::Line> FindLyrics(const LookupJob& job) {
    if (!LookupCurrent(job)) {
        return {};
    }
    std::optional<track::Title> title;
    {
        Body body(track::kMaxOembedBytes);
        int status = Fetch(track::OembedUrl(job.video_id), &body);
        ESP_LOGI(TAG, "Lyrics lookup: oEmbed HTTP %d", status);
        if (status == 200) {
            title = track::ParseOembed(body.view());
        }
    }
    if (!title || !LookupCurrent(job)) {
        return {};
    }
    track::Query query = track::CleanTitle(title->title, title->channel);
    title.reset();
    if (query.track.empty()) {
        ESP_LOGI(TAG, "Lyrics lookup: the title has no track name");
        return {};
    }
    std::vector<track::Entry> entries;
    if (!query.artist.empty()) {
        Body body(track::kMaxGetBytes);
        int status = Fetch(track::LrclibGetUrl(query.artist, query.track, job.duration_s), &body);
        if (status == 200) {
            entries = track::ParseEntries(body.view(), job.duration_s);
        }
        ESP_LOGI(TAG, "Lyrics lookup: LRCLIB get HTTP %d, %u version(s)", status,
                 static_cast<unsigned>(entries.size()));
    }
    if (!LookupCurrent(job)) {
        return {};
    }
    if (!track::HasMatch(entries, job.duration_s)) {
        Body body(track::kMaxSearchBytes);
        int status = Fetch(track::LrclibSearchUrl(query.artist, query.track), &body);
        if (status == 200) {
            track::MergeEntries(entries, track::ParseEntries(body.view(), job.duration_s));
        }
        ESP_LOGI(TAG, "Lyrics lookup: LRCLIB search HTTP %d, %u version(s) in all", status,
                 static_cast<unsigned>(entries.size()));
        if (!LookupCurrent(job)) {
            return {};
        }
    }
    auto chosen = track::ChooseEntry(entries, job.duration_s);
    return chosen ? track::LinesFromLrc(entries[*chosen].lrc) : std::vector<lyrics::Line>();
}

// Runs the lookup and, if the video is still the one followed, arms what it found.
void LookupWork(LookupJob* owned) {
    std::unique_ptr<LookupJob> job(owned);
    std::vector<lyrics::Line> lines = FindLyrics(*job);
    size_t count = lines.size();
    {
        std::lock_guard<std::mutex> lock(music.mutex);
        if (music.generation == job->generation && music.follow.on &&
            music.follow.lookup == job->lookup && music.follow.phase == FollowPhase::kLooking) {
            int64_t now = NowMs();
            if (!lines.empty()) {
                music.session.Load(job->video_id, std::move(lines), now);
                music.follow.phase = FollowPhase::kShowing;
                music.follow.from_lookup = true;
                // The video is already playing: ask the TV where it is right away.
                music.asked_ms = 0;
            } else {
                music.follow.phase = FollowPhase::kIdle;
                music.follow.since_ms = now;
            }
        } else {
            count = 0;
            ESP_LOGI(TAG, "Lyrics lookup: the video changed, result dropped");
        }
    }
    ESP_LOGI(TAG, "Lyrics lookup done: %u line(s)", static_cast<unsigned>(count));
}

void MusicLookupTask(void* arg) {
    NarsilWaitForNetwork();
    LookupWork(static_cast<LookupJob*>(arg));
    vTaskDelete(nullptr);
}

// With music.mutex held: a command on the session failed with `status`. Only the session it used
// is lost, and the poll task rejoins it within its caps; one already rejoined has a new token.
void NoteSessionLostLocked(int status, uint32_t generation, const std::string& token) {
    if (track::AskSessionLost(status) && music.generation == generation && music.token == token &&
        !music.rejoining && music.follow.on) {
        music.lost = true;
        if (music.poll != nullptr) {
            music.poll->Close();
        }
    }
}

// On the TV task: asks the TV where the song is. The answer arrives on the event stream.
void RunMusicAsk() {
    std::string url;
    std::string body;
    std::string token;
    uint32_t generation;
    {
        std::lock_guard<std::mutex> lock(music.mutex);
        if (!music.ask_queued) {
            return;
        }
        music.ask_queued = false;
        music.asking = true;
        music.asked_ms = NowMs();
        url = lounge::CommandUrl(music.token, music.bind, kLoungeName, ++music.rid);
        body = lounge::CommandBody("getNowPlaying", music.ofs++);
        token = music.token;
        generation = music.generation;
    }
    std::string error;
    auto reply = Send("getNowPlaying", "POST", url, body, false, &error);
    if (!reply || reply->status != 200) {
        int status = reply ? reply->status : -1;
        ESP_LOGW(TAG, "YouTube getNowPlaying failed: %s (free internal RAM %u bytes)",
                 reply ? ("HTTP " + std::to_string(status)).c_str() : error.c_str(),
                 static_cast<unsigned>(FreeInternalRam()));
        std::lock_guard<std::mutex> lock(music.mutex);
        music.asking = false;
        NoteSessionLostLocked(status, generation, token);
    }
}

// On the TV task: joins the Lounge session again for the poll task, which waits for the answer.
// The app is never launched: one that was closed ends the lyrics.
void RunMusicRejoin(uint32_t generation) {
    {
        std::lock_guard<std::mutex> lock(music.mutex);
        if (music.generation != generation || music.rejoin != Rejoin::kPending) {
            return;
        }
    }
    std::string token;
    lounge::BindSession session;
    std::string error;
    bool joined = OpenLounge(false, &token, &session, &error);
    Rejoin result = joined ? Rejoin::kJoined : error.empty() ? Rejoin::kClosed : Rejoin::kFailed;
    {
        std::lock_guard<std::mutex> lock(music.mutex);
        if (music.generation != generation || music.rejoin != Rejoin::kPending) {
            ESP_LOGI(TAG, "YouTube rejoin: the song changed, result dropped");
            return;
        }
        if (joined) {
            music.token = std::move(token);
            music.bind = std::move(session);
            music.rid = 1;
            music.ofs = track::FirstCommandOfs(false);
            music.asking = false;
            music.ask_queued = false;
            // Where the video is, as soon as the events are back: the clock drifted meanwhile
            // and the video may have changed.
            music.asked_ms = 0;
            music.resync = true;
        }
        music.rejoin = result;
    }
    if (joined) {
        ESP_LOGI(TAG, "YouTube session rejoined");
    } else if (result == Rejoin::kFailed) {
        ESP_LOGW(TAG, "YouTube rejoin failed: %s (free internal RAM %u bytes)", error.c_str(),
                 static_cast<unsigned>(FreeInternalRam()));
    }
}

// On the TV task: asks the TV's DIAL server whether YouTube is still open after a nowPlaying
// with no video. Closed ends the lyrics; open keeps following and asks where the video is.
void RunMusicClosedCheck(uint32_t generation) {
    {
        std::lock_guard<std::mutex> lock(music.mutex);
        if (music.generation != generation || music.closed_check != ClosedCheck::kQueued) {
            return;
        }
    }
    std::string ip;
    {
        std::lock_guard<std::mutex> lock(shared.mutex);
        ip = shared.ip;
    }
    std::string state;
    std::string error;
    std::string screen = DialScreenId(lounge::DialAppUrl(ip), &state, &error);
    // With no DIAL answer the TV may just be busy: the events decide, so keep following.
    bool open = !error.empty() || track::AppOpen(state, !screen.empty());
    std::lock_guard<std::mutex> lock(music.mutex);
    if (music.generation != generation || music.closed_check != ClosedCheck::kQueued) {
        return;
    }
    music.closed_check = ClosedCheck::kNone;
    ESP_LOGI(TAG, "YouTube DIAL: %s, screen %s: %s", state.empty() ? "?" : state.c_str(),
             screen.empty() ? "missing" : "found", open ? "still open" : "closed: lyrics off");
    if (open) {
        // One more ask, in case a video started meanwhile; empty answers after it need no check.
        music.open_no_video = true;
        music.resync = true;
        return;
    }
    music.session.Off();
    StopTasksLocked();
    HeadLinkShowLyrics(HeadLyricsView::kOff, "");
}

// With the generation's state set: starts the two tasks of a song's lyrics; ends everything when
// they cannot start.
bool LaunchMusicTasks(uint32_t generation) {
    void* arg = reinterpret_cast<void*>(static_cast<uintptr_t>(generation));
    bool started = xTaskCreate(MusicPollTask, "yt_events", 10240, arg, 2, nullptr) == pdPASS;
    started = started && xTaskCreate(MusicLyricsTask, "yt_lyrics", 4096, arg, 2, nullptr) == pdPASS;
    if (!started) {
        ESP_LOGE(TAG, "Could not start the lyrics tasks");
        std::lock_guard<std::mutex> lock(music.mutex);
        music.session.Off();
        StopTasksLocked();
    }
    return started;
}

// After a cast: follows the video if its lyrics are armed, and the videos YouTube plays after
// it; casting any other video ends the lyrics. `cast` says whether this session sent setPlaylist
// as its message 0; a session joined again for a video cast moments ago did not.
void StartMusic(const std::string& video_id, const std::string& token,
                const lounge::BindSession& session, bool cast) {
    uint32_t generation;
    {
        std::lock_guard<std::mutex> lock(music.mutex);
        StopTasksLocked();
        if (!music.session.armed() || music.session.video_id() != video_id) {
            music.session.Off();
            HeadLinkShowLyrics(HeadLyricsView::kOff, "");
            return;
        }
        music.token = token;
        music.bind = session;
        music.rid = 1;
        music.ofs = track::FirstCommandOfs(cast);
        music.healthy = false;
        music.rejoin_budget.NewSong();
        music.asked_ms = 0;
        music.follow.on = true;
        music.follow.phase = FollowPhase::kShowing;
        music.follow.video_id = video_id;
        generation = music.generation;
    }
    if (LaunchMusicTasks(generation)) {
        ESP_LOGI(TAG, "Following the song for its lyrics");
    }
}

// Follows what YouTube plays with nothing armed: the first answer to getNowPlaying is taken for
// a new video, whose lyrics the lookup finds like those of any video after the cast one. A stop
// or a new song since `requested` (the music generation when the request was made) cancels it.
void StartFollowOnly(const std::string& token, const lounge::BindSession& session,
                     uint32_t requested) {
    uint32_t generation;
    {
        std::lock_guard<std::mutex> lock(music.mutex);
        if (music.generation != requested) {
            ESP_LOGI(TAG, "The lyrics were stopped or changed: not following YouTube");
            return;
        }
        StopTasksLocked();
        music.session.Off();
        HeadLinkShowLyrics(HeadLyricsView::kOff, "");
        music.token = token;
        music.bind = session;
        music.rid = 1;
        music.ofs = track::FirstCommandOfs(false);
        music.healthy = false;
        music.rejoin_budget.NewSong();
        music.asked_ms = 0;
        music.resync = true;
        music.follow.on = true;
        music.follow.phase = FollowPhase::kIdle;
        music.follow.video_id.clear();
        music.follow.since_ms = NowMs();
        generation = music.generation;
    }
    if (LaunchMusicTasks(generation)) {
        ESP_LOGI(TAG, "Following what YouTube plays for its lyrics");
    }
}

// On the TV task: joins the TV's open YouTube app and follows it. The tool has answered already,
// so the outcome is only logged.
void RunMusicFollow(uint32_t requested) {
    std::string token;
    lounge::BindSession session;
    std::string error;
    if (OpenLounge(false, &token, &session, &error)) {
        StartFollowOnly(token, session, requested);
    } else if (error.empty()) {
        ESP_LOGI(TAG, "YouTube is not open on the TV: nothing to follow");
    } else {
        ESP_LOGW(TAG, "YouTube follow failed: %s (free internal RAM %u bytes)", error.c_str(),
                 static_cast<unsigned>(FreeInternalRam()));
    }
}

enum class SessionSend { kNoSession, kRejoining, kSent, kFailed };

// Sends `name` (next or previous) on the session music follows, like getNowPlaying; kFailed comes
// with `error` set. A refusal that shows the session is gone leaves the rejoin to the poll task
// and its caps.
SessionSend SendOnMusicSession(const char* name, std::string* error) {
    std::string url;
    std::string body;
    std::string token;
    uint32_t generation;
    {
        std::lock_guard<std::mutex> lock(music.mutex);
        if (!music.follow.on || music.token.empty()) {
            return SessionSend::kNoSession;
        }
        if (music.lost || music.rejoining) {
            return SessionSend::kRejoining;
        }
        url = lounge::CommandUrl(music.token, music.bind, kLoungeName, ++music.rid);
        body = lounge::CommandBody(name, music.ofs++);
        token = music.token;
        generation = music.generation;
        music.resync = true;
    }
    auto reply = Send(name, "POST", url, body, false, error);
    if (reply && reply->status == 200) {
        ESP_LOGI(TAG, "YouTube %s sent", name);
        return SessionSend::kSent;
    }
    int status = reply ? reply->status : -1;
    if (reply) {
        *error = std::string("YouTube refused ") + name + " (HTTP " + std::to_string(status) + ")";
    }
    std::lock_guard<std::mutex> lock(music.mutex);
    NoteSessionLostLocked(status, generation, token);
    return SessionSend::kFailed;
}

// The previous or next video on the TV's YouTube, on the session music follows. With none, it
// joins the open app once, as the lyrics follow does, and later commands reuse that session. The
// app is never launched, and a failed command is not retried.
void SkipYouTube(const Command& command, std::string* error) {
    const char* name = command.action == "next_video" ? "next" : "previous";
    SessionSend sent = SendOnMusicSession(name, error);
    if (sent == SessionSend::kRejoining) {
        *error = "the YouTube session is reconnecting; try again in a moment";
        return;
    }
    if (sent == SessionSend::kSent || sent == SessionSend::kFailed) {
        return;
    }
    uint32_t generation;
    {
        std::lock_guard<std::mutex> lock(music.mutex);
        generation = music.generation;
    }
    std::string token;
    lounge::BindSession session;
    if (!OpenLounge(false, &token, &session, error)) {
        if (error->empty()) {
            *error = "YouTube is not open on the TV";
        }
        return;
    }
    StartFollowOnly(token, session, generation);
    SessionSend retried = SendOnMusicSession(name, error);
    if ((retried == SessionSend::kNoSession || retried == SessionSend::kRejoining) &&
        error->empty()) {
        *error = "the YouTube session ended before the command was sent";
    }
}

void StopMusic() {
    std::lock_guard<std::mutex> lock(music.mutex);
    music.session.Off();
    StopTasksLocked();
    HeadLinkShowLyrics(HeadLyricsView::kOff, "");
}
#endif

// Returns the error, or "" when the command went through.
std::string RunCommand(const Command& command) {
    if (command.action == "on") {
        SendWake();
        return "";
    }
    if (command.action == "play_youtube") {
        std::string error;
        PlayYouTube(command, &error);
        SetError(error);
        return error;
    }
    if (command.action == "stop_youtube") {
        std::string error;
        StopYouTube(&error);
        SetError(error);
        return error;
    }
    if (command.action == "next_video" || command.action == "previous_video") {
        std::string error;
#ifdef CONFIG_NARSIL_HEAD_LINK
        SkipYouTube(command, &error);
#else
        error = "the previous and next videos need the head link";
#endif
        SetError(error);
        return error;
    }
    Session session;
    std::string error;
    if (!OpenPaired(session, &error)) {
        SetError(error);
        return error;
    }
    const std::string& action = command.action;
    if (action == "off") {
        session.Request("system/turnOff", "", &error);
    } else if (action == "mute" || action == "unmute") {
        session.Request("audio/setMute",
                        action == "mute" ? R"({"mute":true})" : R"({"mute":false})", &error);
    } else if (action == "set_volume" || action == "volume_up" || action == "volume_down") {
        int target = command.level;
        if (action != "set_volume") {
            int volume = -1;
            bool muted = false;
            if (Json audio = session.Request("audio/getVolume", "", &error)) {
                ReadVolume(audio.get(), &volume, &muted);
            }
            int step = command.level > 0 ? command.level : kDefaultVolumeStep;
            target = volume < 0 ? -1 : volume + (action == "volume_up" ? step : -step);
        }
        if (target >= 0 || action == "set_volume") {
            target = std::clamp(target, 0, 100);
            session.Request("audio/setVolume", "{\"volume\":" + std::to_string(target) + "}",
                            &error);
        }
    } else if (action == "open_app") {
        Json points = session.Request("com.webos.applicationManager/listLaunchPoints", "", &error);
        auto apps = ParseChoices(
            points ? cJSON_GetObjectItem(points.get(), "launchPoints") : nullptr, "title");
        std::string id = ChoiceId(apps, command.value);
        if (id.empty()) {
            error = error.empty() ? "no app on the TV matches \"" + command.value + "\"" : error;
        } else {
            session.Request("system.launcher/launch", "{\"id\":" + webos::JsonString(id) + "}",
                            &error);
        }
    } else if (action == "input") {
        Json devices = session.Request("tv/getExternalInputList", "", &error);
        auto inputs = ParseChoices(
            devices ? cJSON_GetObjectItem(devices.get(), "devices") : nullptr, "label");
        std::string id = ChoiceId(inputs, command.value);
        if (id.empty()) {
            error = error.empty() ? "no input on the TV matches \"" + command.value + "\"" : error;
        } else {
            session.Request("tv/switchInput", "{\"inputId\":" + webos::JsonString(id) + "}",
                            &error);
        }
    }
    if (action == "off") {
        std::lock_guard<std::mutex> lock(shared.mutex);
        shared.power = error.empty() ? "off" : shared.power;
    } else {
        RefreshState(session, false);
    }
    SetError(error);
    return error;
}

void RunRefresh() {
    Session session;
    std::string error;
    if (!OpenPaired(session, &error)) {
        if (!error.empty()) {
            ESP_LOGI(TAG, "%s", error.c_str());
        }
        return;
    }
    bool lists;
    {
        std::lock_guard<std::mutex> lock(shared.mutex);
        lists = shared.apps.empty() || shared.inputs.empty();
    }
    RefreshState(session, lists);
    SetError("");
}

bool Paired() {
    std::lock_guard<std::mutex> lock(shared.mutex);
    return !shared.key.empty();
}

void DropJobs(const char* reason) {
    std::lock_guard<std::mutex> lock(shared.mutex);
    if (!shared.jobs.empty()) {
        for (const Job& job : shared.jobs) {
            if (job.kind == JobKind::kCommand) {
                RecordOutcomeLocked(job.id, reason);
            }
        }
        shared.jobs.clear();
        shared.last_error = reason;
    }
}

void WebOsTvTask(void*) {
    NarsilWaitForNetwork();
    bool first = true;
    while (true) {
        TickType_t wait = Paired() ? kRefreshPeriod : portMAX_DELAY;
        if (first && Paired()) {
            wait = kFirstRefresh;
        }
        first = false;
        bool woken = ulTaskNotifyTake(pdTRUE, wait) > 0;
        if (!NarsilNetworkReady()) {
            DropJobs("the belly is not connected to the network");
            first = true;
            continue;
        }
        if (!woken) {
            RunDiscover();
            RunRefresh();
            continue;
        }
        while (auto job = NextJob()) {
            std::string error;
            switch (job->kind) {
                case JobKind::kDiscover:
                    RunDiscover();
                    break;
                case JobKind::kPair:
                    RunPair(job->tv);
                    break;
                case JobKind::kCommand:
                    error = RunCommand(job->command);
                    break;
                case JobKind::kRefresh:
                    RunRefresh();
                    break;
                case JobKind::kMusicAsk:
#ifdef CONFIG_NARSIL_HEAD_LINK
                    RunMusicAsk();
#endif
                    break;
                case JobKind::kMusicRejoin:
#ifdef CONFIG_NARSIL_HEAD_LINK
                    RunMusicRejoin(job->serial);
#endif
                    break;
                case JobKind::kMusicClosedCheck:
#ifdef CONFIG_NARSIL_HEAD_LINK
                    RunMusicClosedCheck(job->serial);
#endif
                    break;
                case JobKind::kMusicFollow:
#ifdef CONFIG_NARSIL_HEAD_LINK
                    RunMusicFollow(job->serial);
#endif
                    break;
            }
            FinishJob(*job, error);
        }
    }
}

std::string PrintAndFree(cJSON* json) {
    char* text = cJSON_PrintUnformatted(json);
    std::string result = text ? text : "{}";
    cJSON_free(text);
    cJSON_Delete(json);
    return result;
}

void AddLabels(cJSON* json, const char* name, const std::vector<Choice>& choices, size_t limit) {
    cJSON* list = cJSON_AddArrayToObject(json, name);
    for (size_t i = 0; i < choices.size() && i < limit; i++) {
        const std::string& label = choices[i].label.empty() ? choices[i].id : choices[i].label;
        cJSON_AddItemToArray(list, cJSON_CreateString(label.c_str()));
    }
}

std::string StatusJson() {
    cJSON* json = cJSON_CreateObject();
    std::lock_guard<std::mutex> lock(shared.mutex);
    cJSON_AddBoolToObject(json, "set_up", !shared.key.empty());
    cJSON_AddBoolToObject(json, "pairing", shared.pairing);
    if (!shared.name.empty()) {
        cJSON_AddStringToObject(json, "name", shared.name.c_str());
    }
    cJSON_AddBoolToObject(json, "reachable", shared.reachable);
    if (!shared.power.empty()) {
        cJSON_AddStringToObject(json, "power", shared.power.c_str());
    }
    if (shared.volume >= 0) {
        cJSON_AddNumberToObject(json, "volume", shared.volume);
        cJSON_AddBoolToObject(json, "muted", shared.muted);
    }
    if (!shared.app.empty()) {
        cJSON_AddStringToObject(json, "app", shared.app.c_str());
    }
    AddLabels(json, "apps", shared.apps, 20);
    AddLabels(json, "inputs", shared.inputs, 10);
    cJSON_AddBoolToObject(json, "can_turn_on", !shared.macs.empty());
    if (!shared.last_error.empty()) {
        cJSON_AddStringToObject(json, "last_error", shared.last_error.c_str());
    }
    return PrintAndFree(json);
}

std::string CandidatesJson() {
    cJSON* json = cJSON_CreateObject();
    cJSON* devices = cJSON_AddArrayToObject(json, "tvs");
    std::lock_guard<std::mutex> lock(shared.mutex);
    for (size_t i = 0; i < shared.candidates.size(); i++) {
        const Tv& tv = shared.candidates[i];
        cJSON* item = cJSON_CreateObject();
        cJSON_AddNumberToObject(item, "index", static_cast<double>(i));
        cJSON_AddStringToObject(item, "name", tv.name.c_str());
        cJSON_AddStringToObject(item, "ip", tv.ip.c_str());
        cJSON_AddBoolToObject(item, "paired", tv.usn == shared.usn && !shared.key.empty());
        cJSON_AddItemToArray(devices, item);
    }
    if (shared.candidates.empty()) {
        cJSON_AddStringToObject(json, "note",
                                "No LG TV found yet; searching again. The TV must be on. Ask again "
                                "in a few seconds.");
    }
    return PrintAndFree(json);
}

// The reason a command cannot be queued now, or "" when it can.
std::string RefuseCommand(const Command& command) {
    std::string invalid = webos::ValidateCommand(command);
    if (!invalid.empty()) {
        return invalid;
    }
    std::lock_guard<std::mutex> lock(shared.mutex);
    if (shared.key.empty()) {
        return "The TV is not set up yet: use self.tv.setup first.";
    }
    if (shared.pairing) {
        return "The TV is being paired; try again in a moment.";
    }
    if (command.action == "on" && shared.macs.empty()) {
        return "The TV did not report a MAC address, so it cannot be turned on from here; turn it "
               "on with the remote.";
    }
    const std::vector<Choice>* known = command.action == "open_app" ? &shared.apps
                                       : command.action == "input"  ? &shared.inputs
                                                                    : nullptr;
    if (known != nullptr && !known->empty() && !webos::MatchChoice(*known, command.value)) {
        std::string names;
        for (size_t i = 0; i < known->size() && i < 20; i++) {
            names +=
                (i ? ", " : "") + ((*known)[i].label.empty() ? (*known)[i].id : (*known)[i].label);
        }
        return "No match for \"" + command.value + "\". Available: " + names;
    }
    return "";
}

ToolResult Control(const PropertyList& properties) {
    std::string action = properties["action"].value<std::string>();
    ESP_LOGI(TAG, "Tool self.tv.control: %s \"%s\" %d", action.c_str(),
             properties["value"].value<std::string>().c_str(), properties["level"].value<int>());
    TvCommandResult result = WebOsTvControl(action, properties["value"].value<std::string>(),
                                            properties["level"].value<int>());
    if (result.job == 0) {
        return std::unexpected(result.error);
    }
    if (action == "on") {
        return std::string(
            "Wake-on-LAN sent. The TV turns on in a few seconds if \"Turn on via Wi-Fi\" is "
            "enabled on it.");
    }
    return std::string("Sent to the TV.");
}

// Queues a refresh unless one was queued in the last kStatusRefreshGap.
void RefreshThrottled() {
    TickType_t now = xTaskGetTickCount();
    {
        std::lock_guard<std::mutex> lock(shared.mutex);
        if (shared.key.empty() ||
            (shared.last_refresh != 0 && now - shared.last_refresh < kStatusRefreshGap)) {
            return;
        }
        shared.last_refresh = now;
    }
    Enqueue(Job{JobKind::kRefresh, {}, {}});
}

ToolResult GetStatus(const PropertyList&) {
    ESP_LOGI(TAG, "Tool self.tv.get_status");
    RefreshThrottled();
    return StatusJson();
}

void Forget() {
    {
        std::lock_guard<std::mutex> lock(shared.mutex);
        shared.usn.clear();
        shared.name.clear();
        shared.ip.clear();
        shared.key.clear();
        shared.pin.clear();
        shared.macs.clear();
        shared.reachable = false;
        shared.power.clear();
        shared.volume = -1;
        shared.app.clear();
        shared.apps.clear();
        shared.inputs.clear();
        shared.last_error.clear();
    }
    SaveSettings();
}

ToolResult Setup(const PropertyList& properties) {
    std::string action = properties["action"].value<std::string>();
    int index = properties["index"].value<int>();
    ESP_LOGI(TAG, "Tool self.tv.setup: %s %d", action.c_str(), index);
    if (action == "list") {
        Enqueue(Job{JobKind::kDiscover, {}, {}});
        return CandidatesJson();
    }
    if (action == "forget") {
        Forget();
        return std::string("The TV is no longer set up.");
    }
    if (action != "pair") {
        return std::unexpected(std::string("action must be list, pair or forget"));
    }
    std::optional<Tv> tv;
    {
        std::lock_guard<std::mutex> lock(shared.mutex);
        if (index >= 0 && index < static_cast<int>(shared.candidates.size())) {
            tv = shared.candidates[index];
        }
    }
    if (!tv) {
        return std::unexpected(std::string("No TV with that index: use action \"list\"."));
    }
    if (!Enqueue(Job{JobKind::kPair, {}, *tv})) {
        return std::unexpected(std::string("The TV is busy; try again in a moment."));
    }
    return std::string(
        "A pairing request is on its way to the TV. The owner must accept it on the TV screen "
        "with the remote within a minute; then check with self.tv.get_status.");
}

#ifdef CONFIG_NARSIL_HEAD_LINK
// Follows what the TV's YouTube plays, with its lyrics found like those of the next videos. Like
// self.tv.control it only queues the work: the tool runs on the main loop, and the TV task joins
// YouTube and logs the outcome.
ToolResult FollowTool() {
    {
        std::lock_guard<std::mutex> lock(shared.mutex);
        if (shared.key.empty()) {
            return std::unexpected(
                std::string("The TV is not set up yet: use self.tv.setup first."));
        }
    }
    uint32_t generation;
    {
        std::lock_guard<std::mutex> lock(music.mutex);
        generation = music.generation;
    }
    if (!Enqueue(Job{JobKind::kMusicFollow, {}, {}, generation})) {
        return std::unexpected(std::string("The TV is busy; try again in a moment."));
    }
    return std::string(
        "Looking for the lyrics of what YouTube plays; if YouTube is not open on the TV, "
        "Anduril's face stays.");
}

ToolResult LyricsTool(const PropertyList& properties) {
    std::string action = properties["action"].value<std::string>();
    std::string video_id = properties["video_id"].value<std::string>();
    std::string lines = properties["lines"].value<std::string>();
    ESP_LOGI(TAG, "Tool self.tv.lyrics: %s, %u bytes", action.c_str(),
             static_cast<unsigned>(lines.size()));
    if (action == "off") {
        StopMusic();
        return std::string("Lyrics off: the head shows Anduril's face.");
    }
    if (action == "follow") {
        return FollowTool();
    }
    if (action != "load") {
        return std::unexpected(std::string("action must be follow, load or off"));
    }
    if (!webos::IsYouTubeVideoId(video_id)) {
        return std::unexpected(std::string("load needs video_id: the 11-character YouTube id"));
    }
    auto parsed = lyrics::Parse(lines);
    if (!parsed || parsed->empty()) {
        return std::unexpected(std::string("The lyrics are malformed."));
    }
    size_t count = parsed->size();
    {
        std::lock_guard<std::mutex> lock(music.mutex);
        StopTasksLocked();
        music.session.Load(video_id, std::move(*parsed), NowMs());
        HeadLinkShowLyrics(HeadLyricsView::kOff, "");
    }
    ESP_LOGI(TAG, "Lyrics armed: %u lines", static_cast<unsigned>(count));
    return std::string("Lyrics ready: they show on the head while that video plays.");
}
#endif

void RegisterTools() {
    auto& server = McpServer::GetInstance();
#ifdef CONFIG_NARSIL_HEAD_LINK
    server.AddTool(
        "self.tv.lyrics",
        "Time-synced lyrics on Anduril's head for the song on the TV.\n"
        "action \"off\": hide the lyrics and show Anduril's face again; use it when the owner "
        "says \"quita la letra\".\n"
        "action \"follow\": show the lyrics of what YouTube is already playing on the TV, and of "
        "the videos after it; call it when the owner says \"pon la letra de lo que está "
        "sonando\". It answers an error when YouTube is not open on the TV: say so.\n"
        "action \"load\": the server's play_song tool calls it before casting video_id; lines "
        "holds the lyrics. Never call load yourself.",
        PropertyList({Property("action", kPropertyTypeString).SetMaxLength(8),
                      Property("video_id", kPropertyTypeString, std::string("")).SetMaxLength(11),
                      Property("lines", kPropertyTypeString, std::string(""))
                          .SetMaxLength(lyrics::kMaxPayload)}),
        LyricsTool);
#endif
    server.AddTool(
        "self.tv.control",
        "Control the owner's LG TV.\n"
        "action: on, off, volume_up, volume_down, set_volume, mute, unmute, open_app, input, "
        "play_youtube, stop_youtube, next_video, previous_video.\n"
        "level: for set_volume the volume 0-100; for volume_up and volume_down the step "
        "(-1 means 5); otherwise -1.\n"
        "value: for open_app the app name (YouTube, Netflix...); for input the input name or "
        "number (HDMI 1, HDMI 2...); for play_youtube the 11-character video id that "
        "search_youtube returned. play_youtube opens the TV's YouTube app if needed and casts "
        "that video to it, like a phone's cast button; it can take up to 20 seconds. "
        "stop_youtube stops the video or song playing on the TV (\"para la música\").\n"
        "next_video and previous_video press the TV's YouTube next and previous buttons, for "
        "\"pasa a la siguiente canción\" or \"pon la anterior\" while YouTube plays on the TV; "
        "they never search.\n"
        "\"on\" uses Wake-on-LAN and works only if \"Turn on via Wi-Fi\" is enabled on the TV. "
        "The command runs in the background; confirm it briefly.",
        PropertyList({Property("action", kPropertyTypeString).SetMaxLength(16),
                      Property("value", kPropertyTypeString, std::string("")).SetMaxLength(48),
                      Property("level", kPropertyTypeInteger, -1, -1, 100)}),
        Control);
    server.AddTool("self.tv.get_status",
                   "The TV as it is now: whether it is set up and reachable, power, volume, mute, "
                   "the open app, and the apps and inputs it has.",
                   PropertyList(), GetStatus);
    server.AddTool(
        "self.tv.setup",
        "One-time pairing with the owner's LG TV, which must be on. Call it with action \"list\" "
        "right away when the owner says \"configura el televisor\" or when self.tv.control "
        "answers that the TV is not set up; then pair the TV found.\n"
        "action \"list\": the LG TVs found on the home network (index, name, IP).\n"
        "action \"pair\": pair with TV `index`; the TV shows a request that the owner accepts "
        "with the remote within a minute.\n"
        "action \"forget\": forget the TV.",
        PropertyList(
            {Property("action", kPropertyTypeString).SetMaxLength(8),
             Property("index", kPropertyTypeInteger, 0, 0, static_cast<int>(kMaxCandidates) - 1)}),
        Setup);
}

}  // namespace

void StartWebOsTv() {
    {
        Settings settings(kSettingsNamespace, false);
        shared.usn = settings.GetString("usn");
        shared.name = settings.GetString("name");
        shared.ip = settings.GetString("ip");
        shared.key = settings.GetString("key");
        shared.pin = settings.GetString("pin");
        shared.macs = settings.GetString("macs");
    }
    xTaskCreate(WebOsTvTask, "webos_tv", 12288, nullptr, 2, &task);
    RegisterTools();
    ESP_LOGI(TAG, "TV %s", shared.key.empty() ? "not paired" : shared.name.c_str());
}

TvCommandResult WebOsTvControl(const std::string& action, const std::string& value, int level) {
    Command command{action, value, level};
    if (task == nullptr) {
        return {0, "The TV is not started."};
    }
    std::string refused = RefuseCommand(command);
    if (!refused.empty()) {
        return {0, refused};
    }
    uint32_t job = Enqueue(Job{JobKind::kCommand, command, {}});
    if (job == 0) {
        return {0, "The TV is busy; try again in a moment."};
    }
    return {job, ""};
}

TvJobState WebOsTvJobState(uint32_t job, std::string* error) {
    std::lock_guard<std::mutex> lock(shared.mutex);
    bool active = job == shared.running_job ||
                  std::any_of(shared.jobs.begin(), shared.jobs.end(),
                              [job](const Job& queued) { return queued.id == job; });
    switch (shared.outcomes.Find(job, active, error)) {
        case webos::JobOutcomes::State::kPending:
            return TvJobState::kPending;
        case webos::JobOutcomes::State::kDone:
            return TvJobState::kDone;
        case webos::JobOutcomes::State::kFailed:
            return TvJobState::kFailed;
        default:
            return TvJobState::kUnknown;
    }
}

TvSnapshot WebOsTvSnapshot() {
    std::lock_guard<std::mutex> lock(shared.mutex);
    TvSnapshot snapshot;
    snapshot.paired = !shared.key.empty();
    snapshot.reachable = shared.reachable;
    snapshot.power = shared.power;
    snapshot.volume = shared.volume;
    snapshot.muted = shared.muted;
    snapshot.reads = shared.reads;
    return snapshot;
}

void WebOsTvRefresh() {
    if (task != nullptr) {
        RefreshThrottled();
    }
}
