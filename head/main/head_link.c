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
    ESP_ERROR_CHECK(uart_set_pin(BELLY_UART, BELLY_UART_TX, BELLY_UART_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    ESP_ERROR_CHECK(gpio_pullup_en(BELLY_UART_RX));
    link_reader_reset(&reader);

    uart_write_bytes(BELLY_UART, LINK_HELLO, strlen(LINK_HELLO));
    if (uart_wait_tx_done(BELLY_UART, pdMS_TO_TICKS(100)) != ESP_OK) {
        ESP_LOGW(TAG, "hello may be cut short");
    }
    ESP_ERROR_CHECK(gpio_reset_pin(BELLY_UART_TX));
    ESP_ERROR_CHECK(gpio_pullup_dis(BELLY_UART_TX));
    ESP_LOGI(TAG, "hello sent on GPIO%d, listening on GPIO%d; TX released", BELLY_UART_TX, BELLY_UART_RX);
}

bool head_link_poll(head_state_t *state, int timeout_ms)
{
    const TickType_t start = xTaskGetTickCount();
    const TickType_t wait = pdMS_TO_TICKS(timeout_ms);
    while (true) {
        TickType_t elapsed = xTaskGetTickCount() - start;
        if (elapsed >= wait) {
            return false;
        }
        uint8_t byte;
        if (uart_read_bytes(BELLY_UART, &byte, 1, wait - elapsed) != 1) {
            return false;
        }
        if (link_reader_feed(&reader, byte, state)) {
            return true;
        }
    }
}
