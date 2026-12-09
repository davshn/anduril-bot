#include "narsil/belly_console.h"

#include <driver/uart.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <cstdio>
#include <mutex>
#include <vector>

#define TAG "BellyConsole"

namespace {

constexpr uart_port_t kConsoleUart = UART_NUM_0;
constexpr size_t kConsoleLine = 640;

std::mutex mutex;
std::vector<BellyConsoleHandler> handlers;
bool started = false;

void Dispatch(const std::string& line) {
    std::lock_guard<std::mutex> lock(mutex);
    for (const auto& handler : handlers) {
        if (handler(line)) {
            // stdout is not line buffered here: without this, the answer waits for the next one.
            std::fflush(stdout);
            return;
        }
    }
}

void ConsoleTask(void*) {
    std::string line;
    bool overflow = false;
    while (true) {
        uint8_t c;
        if (uart_read_bytes(kConsoleUart, &c, 1, portMAX_DELAY) != 1 || c == '\r') {
            continue;
        }
        if (c != '\n') {
            if (line.size() < kConsoleLine) {
                line.push_back(static_cast<char>(c));
            } else {
                overflow = true;
            }
            continue;
        }
        if (!overflow) {
            Dispatch(line);
        }
        line.clear();
        overflow = false;
    }
}

}  // namespace

void AddBellyConsoleHandler(BellyConsoleHandler handler) {
    std::lock_guard<std::mutex> lock(mutex);
    handlers.push_back(std::move(handler));
}

void StartBellyConsole() {
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (started) {
            return;
        }
        started = true;
    }
    if (uart_driver_install(kConsoleUart, 512, 0, 0, nullptr, 0) == ESP_OK) {
        xTaskCreate(ConsoleTask, "belly_console", 4096, nullptr, 2, nullptr);
    } else {
        ESP_LOGW(TAG, "USB console input unavailable: secrets cannot be set");
    }
}
