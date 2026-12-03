#include "head_link.h"

#include <driver/gpio.h>
#include <driver/uart.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <atomic>
#include <deque>
#include <functional>
#include <mutex>
#include <string>

#include "application.h"
#include "head_protocol.h"

#define TAG "HeadLink"

namespace {

constexpr uart_port_t kUart = UART_NUM_1;
constexpr int kTxGpio = CONFIG_NARSIL_HEAD_LINK_TX_GPIO;
constexpr int kRxGpio = CONFIG_NARSIL_HEAD_LINK_RX_GPIO;
constexpr int kRxBufferSize = 256;
constexpr TickType_t kPollPeriod = pdMS_TO_TICKS(100);
constexpr TickType_t kRepeatPeriod = pdMS_TO_TICKS(5000);
constexpr const char* kBasePose = "parada";
constexpr int kBaseStage = 1;
constexpr size_t kMaxLightLines = 8;

std::mutex emotion_mutex;
std::string emotion = "neutral";

std::mutex light_mutex;
std::deque<std::string> light_lines;

struct Lyrics {
    HeadLyricsView view = HeadLyricsView::kOff;
    std::string text;
    std::string next;
    bool operator!=(const Lyrics& other) const {
        return view != other.view || text != other.text || next != other.next;
    }
};

std::mutex lyrics_mutex;
Lyrics lyrics;

std::atomic<bool> screen_on{true};

std::mutex wake_mutex;
std::function<void()> on_wake;

void RequestWake() {
    std::function<void()> callback;
    {
        std::lock_guard<std::mutex> lock(wake_mutex);
        callback = on_wake;
    }
    if (callback) {
        callback();
    }
}

std::string CurrentEmotion() {
    std::lock_guard<std::mutex> lock(emotion_mutex);
    return emotion;
}

Lyrics CurrentLyrics() {
    std::lock_guard<std::mutex> lock(lyrics_mutex);
    return lyrics;
}

void Send(const std::string& line) { uart_write_bytes(kUart, line.data(), line.size()); }

void SendLyrics(const Lyrics& shown, char seq) {
    if (shown.view == HeadLyricsView::kOff) {
        Send(HeadLyricsOffLine());
        return;
    }
    for (const std::string& line :
         HeadLyricLines(seq, shown.view == HeadLyricsView::kLine ? shown.text : "")) {
        Send(line);
    }
    for (const std::string& line : HeadLyricNextLines(seq, shown.next)) {
        Send(line);
    }
}

void SendLightLines() {
    std::deque<std::string> pending;
    {
        std::lock_guard<std::mutex> lock(light_mutex);
        pending.swap(light_lines);
    }
    for (const std::string& body : pending) {
        ESP_LOGI(TAG, "Head: light %s", body.c_str());
        Send(HeadLine(body));
    }
}

void HeadLinkTask(void*) {
    HeadLineDetector from_head;
    std::string sent_pose;
    std::string sent_voice;
    std::string sent_emotion;
    Lyrics sent_lyrics;
    bool sent_screen = true;
    char lyrics_seq = '0';
    TickType_t last_sent = 0;
    bool send_now = true;
    while (true) {
        uint8_t buffer[32];
        int count;
        while ((count = uart_read_bytes(kUart, buffer, sizeof(buffer), 0)) > 0) {
            for (int i = 0; i < count; i++) {
                switch (from_head.Feed(buffer[i])) {
                    case HeadRequest::kHello:
                        ESP_LOGI(TAG, "Hello from the head");
                        send_now = true;
                        break;
                    case HeadRequest::kWake:
                        ESP_LOGI(TAG, "The head's BOOT button asks for the screens");
                        screen_on.store(true);
                        RequestWake();
                        break;
                    case HeadRequest::kNone:
                        break;
                }
            }
        }

        DeviceState state = Application::GetInstance().GetDeviceState();
        const char* pose = HeadPoseForState(state, kBasePose);
        const char* voice = HeadVoiceForState(state);
        std::string face = HeadEmotionToSend(CurrentEmotion().c_str());
        Lyrics shown = CurrentLyrics();
        TickType_t now = xTaskGetTickCount();
        if (shown != sent_lyrics) {
            lyrics_seq = HeadNextLyricSeq(lyrics_seq);
            ESP_LOGI(TAG, "Head: lyrics %s",
                     shown.view == HeadLyricsView::kOff    ? "off"
                     : shown.view == HeadLyricsView::kNote ? "note"
                                                           : "line");
            SendLyrics(shown, lyrics_seq);
            sent_lyrics = shown;
        }
        const bool screen = HeadScreenLit(screen_on.load(), shown.view != HeadLyricsView::kOff);
        if (screen != sent_screen) {
            ESP_LOGI(TAG, "Head: screen %s", screen ? "on" : "off");
            Send(HeadScreenLine(screen));
            sent_screen = screen;
        }
        if (send_now || sent_pose != pose || sent_voice != voice || sent_emotion != face ||
            now - last_sent >= kRepeatPeriod) {
            SendLyrics(sent_lyrics, lyrics_seq);
            if (sent_pose != pose || sent_voice != voice || sent_emotion != face) {
                ESP_LOGI(TAG, "Head: pose %s, voice %s, emotion %s", pose, voice, face.c_str());
            }
            Send(HeadPoseLine(pose, kBaseStage));
            Send(HeadVoiceLine(voice));
            Send(HeadEmotionLine(face.c_str()));
            Send(HeadScreenLine(sent_screen));
            sent_pose = pose;
            sent_voice = voice;
            sent_emotion = face;
            last_sent = now;
            send_now = false;
        }
        SendLightLines();
        vTaskDelay(kPollPeriod);
    }
}

}  // namespace

void HeadLinkSetEmotion(const char* value) {
    std::lock_guard<std::mutex> lock(emotion_mutex);
    emotion = value == nullptr ? "" : value;
}

bool HeadLinkSendLight(const std::string& body) {
    std::lock_guard<std::mutex> lock(light_mutex);
    if (light_lines.size() >= kMaxLightLines) {
        return false;
    }
    light_lines.push_back(body);
    return true;
}

void HeadLinkShowLyrics(HeadLyricsView view, const std::string& text, const std::string& next) {
    std::lock_guard<std::mutex> lock(lyrics_mutex);
    lyrics.view = view;
    lyrics.text = view == HeadLyricsView::kLine ? text : "";
    lyrics.next = view == HeadLyricsView::kOff ? "" : next;
}

void HeadLinkSetScreen(bool on) { screen_on.store(on); }

void HeadLinkOnWake(std::function<void()> callback) {
    std::lock_guard<std::mutex> lock(wake_mutex);
    on_wake = std::move(callback);
}

void StartHeadLink() {
    uart_config_t config = {};
    config.baud_rate = 115200;
    config.data_bits = UART_DATA_8_BITS;
    config.parity = UART_PARITY_DISABLE;
    config.stop_bits = UART_STOP_BITS_1;
    config.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    config.source_clk = UART_SCLK_DEFAULT;
    esp_err_t err = uart_driver_install(kUart, kRxBufferSize, 0, 0, nullptr, 0);
    if (err == ESP_OK) {
        err = uart_param_config(kUart, &config);
    }
    if (err == ESP_OK) {
        err = uart_set_pin(kUart, kTxGpio, kRxGpio, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    }
    if (err == ESP_OK) {
        err = gpio_pullup_en(static_cast<gpio_num_t>(kRxGpio));
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "UART setup failed: %s", esp_err_to_name(err));
        return;
    }
    if (xTaskCreate(HeadLinkTask, "head_link", 4096, nullptr, 2, nullptr) != pdPASS) {
        ESP_LOGE(TAG, "Failed to start the head link task");
        return;
    }
    ESP_LOGI(TAG, "Head link on UART1, TX GPIO%d, RX GPIO%d", kTxGpio, kRxGpio);
}
