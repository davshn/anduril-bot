#include "head_link.h"

#include <string.h>
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define BELLY_UART    UART_NUM_1
#define BELLY_UART_TX 14
#define BELLY_UART_RX 13

static const char *TAG = "head_link";

static link_reader_t reader;

// Drives TX only while `line` goes out, then releases it, so the head does not feed an unpowered
// belly through the wire.
static esp_err_t send_and_release(const char *line, const char *name)
{
    esp_err_t err = uart_set_pin(BELLY_UART, BELLY_UART_TX, BELLY_UART_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (err == ESP_OK) {
        err = gpio_pullup_en(BELLY_UART_RX);
    }
    if (err != ESP_OK) {
        return err;
    }
    uart_write_bytes(BELLY_UART, line, strlen(line));
    if (uart_wait_tx_done(BELLY_UART, pdMS_TO_TICKS(100)) != ESP_OK) {
        ESP_LOGW(TAG, "%s may be cut short", name);
    }
    err = gpio_reset_pin(BELLY_UART_TX);
    if (err == ESP_OK) {
        err = gpio_pullup_dis(BELLY_UART_TX);
    }
    return err;
}

void head_link_init(void)
{
    const uart_config_t config = {
        .baud_rate = 115200,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(BELLY_UART, 1024, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(BELLY_UART, &config));
    link_reader_reset(&reader);

    ESP_ERROR_CHECK(send_and_release(LINK_HELLO, "hello"));
    ESP_LOGI(TAG, "hello sent on GPIO%d, listening on GPIO%d; TX released", BELLY_UART_TX, BELLY_UART_RX);
}

void head_link_send_wake(void)
{
    esp_err_t err = send_and_release(LINK_WAKE, "wake");
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "wake not sent: %s", esp_err_to_name(err));
    }
}

bool head_link_poll(head_state_t *state, int timeout_ms)
{
    const TickType_t start = xTaskGetTickCount();
    const TickType_t wait = pdMS_TO_TICKS(timeout_ms);
    while (true) {
        TickType_t elapsed = xTaskGetTickCount() - start;
        uint8_t byte;
        if (uart_read_bytes(BELLY_UART, &byte, 1, elapsed < wait ? wait - elapsed : 0) != 1) {
            return false;
        }
        if (link_reader_feed(&reader, byte, state)) {
            return true;
        }
    }
}
