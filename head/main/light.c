#include "light.h"

#include <stdio.h>
#include <string.h>
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_random.h"
#include "fastcon.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "nvs.h"

#define KEY_NAMESPACE  "light"
#define KEY_NAME       "fastcon"
#define BURST_MS       1000
#define LISTEN_TAIL_MS 200
#define QUEUE_LEN      4
#define CONSOLE_UART   UART_NUM_0
#define CONSOLE_LINE   40
#define ALL_BULBS      0
#define ECHO_MATCH_LEN 22
#define SYNCED_BIT     BIT0

static const char *TAG = "light";

static QueueHandle_t queue;
static EventGroupHandle_t events;
static uint8_t own_addr_type;
static uint8_t key[FASTCON_KEY_LEN];
static volatile bool has_key;
static uint8_t sent_frame[FASTCON_FRAME_LEN];
static volatile bool echoed;

static bool load_key(void)
{
    nvs_handle_t nvs;
    if (nvs_open(KEY_NAMESPACE, NVS_READONLY, &nvs) != ESP_OK) {
        return false;
    }
    size_t len = sizeof(key);
    esp_err_t err = nvs_get_blob(nvs, KEY_NAME, key, &len);
    nvs_close(nvs);
    return err == ESP_OK && len == sizeof(key);
}

static bool save_key(const uint8_t value[FASTCON_KEY_LEN])
{
    nvs_handle_t nvs;
    if (nvs_open(KEY_NAMESPACE, NVS_READWRITE, &nvs) != ESP_OK) {
        return false;
    }
    esp_err_t err = nvs_set_blob(nvs, KEY_NAME, value, FASTCON_KEY_LEN);
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    return err == ESP_OK;
}

static const char *kind_name(light_kind_t kind)
{
    switch (kind) {
    case LIGHT_OFF:
        return "off";
    case LIGHT_ON:
        return "on";
    case LIGHT_BRIGHTNESS:
        return "brightness";
    case LIGHT_RGB:
        return "rgb";
    case LIGHT_WHITE:
        return "white";
    default:
        return "none";
    }
}

static int gap_event(struct ble_gap_event *event, void *arg)
{
    if (event->type != BLE_GAP_EVENT_DISC) {
        return 0;
    }
    const uint8_t *data = event->disc.data;
    uint8_t len = event->disc.length_data;
    for (int i = 0; i + 1 < len;) {
        int field = data[i];
        if (field == 0 || i + 1 + field > len) {
            break;
        }
        if (data[i + 1] == 0xff && field >= 3 + ECHO_MATCH_LEN && data[i + 2] == 0xf0 && data[i + 3] == 0xff &&
            memcmp(&data[i + 4], sent_frame, ECHO_MATCH_LEN) == 0) {
            echoed = true;
        }
        i += field + 1;
    }
    return 0;
}

static void emit(const light_cmd_t *cmd, uint8_t seq, uint8_t *level)
{
    uint8_t light[6];
    uint8_t inner[FASTCON_INNER_LEN];
    uint8_t adv[FASTCON_ADV_LEN];
    size_t light_len = fastcon_light_data(cmd, level, light);
    size_t inner_len = fastcon_group_inner(ALL_BULBS, light, light_len, inner);
    fastcon_frame(key, seq, inner, inner_len, sent_frame);
    size_t adv_len = fastcon_adv_data(sent_frame, adv);
    echoed = false;

    int rc = ble_gap_adv_set_data(adv, (int)adv_len);
    if (rc != 0) {
        ESP_LOGW(TAG, "advertising data rejected (%d)", rc);
        return;
    }
    struct ble_gap_adv_params params = {
        .conn_mode = BLE_GAP_CONN_MODE_NON,
        .disc_mode = BLE_GAP_DISC_MODE_NON,
        .itvl_min = 0x20,
        .itvl_max = 0x40,
    };
    rc = ble_gap_adv_start(own_addr_type, NULL, BLE_HS_FOREVER, &params, gap_event, NULL);
    if (rc != 0) {
        ESP_LOGW(TAG, "advertising failed to start (%d)", rc);
        return;
    }
    struct ble_gap_disc_params disc = {.passive = 1, .filter_duplicates = 0};
    bool listening = ble_gap_disc(own_addr_type, BURST_MS + LISTEN_TAIL_MS, &disc, gap_event, NULL) == 0;
    vTaskDelay(pdMS_TO_TICKS(BURST_MS));
    ble_gap_adv_stop();
    if (listening) {
        vTaskDelay(pdMS_TO_TICKS(LISTEN_TAIL_MS));
        ble_gap_disc_cancel();
    }
    ESP_LOGI(TAG, "sent %s to all bulbs (seq %02x): %s", kind_name(cmd->kind), seq,
             !listening ? "not listening for echoes"
             : echoed   ? "a bulb echoed it"
                        : "no echo heard");
}

static void light_task(void *arg)
{
    uint8_t seq = (uint8_t)esp_random();
    uint8_t level = FASTCON_LEVEL_MAX;
    xEventGroupWaitBits(events, SYNCED_BIT, pdFALSE, pdTRUE, portMAX_DELAY);
    light_cmd_t cmd;
    for (;;) {
        if (xQueueReceive(queue, &cmd, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        if (!has_key) {
            ESP_LOGW(TAG, "no light key: ignoring %s (run head/tools/provision-light-key.ps1)", kind_name(cmd.kind));
            continue;
        }
        xEventGroupWaitBits(events, SYNCED_BIT, pdFALSE, pdTRUE, portMAX_DELAY);
        emit(&cmd, seq++, &level);
    }
}

static int hex_value(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void handle_console(const char *line)
{
    if (strcmp(line, "LIGHTKEY ?") == 0) {
        printf("light key %s\n", has_key ? "present" : "missing");
        return;
    }
    if (strncmp(line, "LIGHTKEY ", 9) != 0) {
        return;
    }
    const char *hex = line + 9;
    uint8_t value[FASTCON_KEY_LEN];
    bool valid = strlen(hex) == 2 * FASTCON_KEY_LEN;
    for (int i = 0; valid && i < FASTCON_KEY_LEN; i++) {
        int high = hex_value(hex[2 * i]);
        int low = hex_value(hex[2 * i + 1]);
        valid = high >= 0 && low >= 0;
        value[i] = (uint8_t)(high << 4 | low);
    }
    if (!valid) {
        printf("light key rejected: expected %d hex digits\n", 2 * FASTCON_KEY_LEN);
        return;
    }
    if (!save_key(value)) {
        printf("light key not saved: NVS error\n");
        return;
    }
    memcpy(key, value, sizeof(key));
    has_key = true;
    printf("light key saved\n");
}

static void console_task(void *arg)
{
    char line[CONSOLE_LINE + 1];
    size_t len = 0;
    bool overflow = false;
    for (;;) {
        uint8_t c;
        if (uart_read_bytes(CONSOLE_UART, &c, 1, portMAX_DELAY) != 1 || c == '\r') {
            continue;
        }
        if (c != '\n') {
            if (len < CONSOLE_LINE) {
                line[len++] = (char)c;
            } else {
                overflow = true;
            }
            continue;
        }
        line[len] = '\0';
        if (!overflow) {
            handle_console(line);
        }
        len = 0;
        overflow = false;
    }
}

static void on_sync(void)
{
    if (ble_hs_util_ensure_addr(0) != 0 || ble_hs_id_infer_auto(0, &own_addr_type) != 0) {
        ESP_LOGE(TAG, "no Bluetooth address");
        return;
    }
    xEventGroupSetBits(events, SYNCED_BIT);
}

static void on_reset(int reason)
{
    xEventGroupClearBits(events, SYNCED_BIT);
    ESP_LOGW(TAG, "Bluetooth host reset (%d)", reason);
}

static void host_task(void *arg)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void light_init(void)
{
    queue = xQueueCreate(QUEUE_LEN, sizeof(light_cmd_t));
    events = xEventGroupCreate();
    has_key = load_key();
    ESP_LOGI(TAG, "light key %s", has_key ? "loaded" : "missing: run head/tools/provision-light-key.ps1");

    if (uart_driver_install(CONSOLE_UART, 256, 0, 0, NULL, 0) == ESP_OK) {
        xTaskCreate(console_task, "light_console", 3072, NULL, 2, NULL);
    } else {
        ESP_LOGW(TAG, "USB console input unavailable: the light key cannot be set");
    }

    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Bluetooth failed to start: %s", esp_err_to_name(err));
        return;
    }
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    nimble_port_freertos_init(host_task);
    xTaskCreate(light_task, "light", 4096, NULL, 3, NULL);
}

void light_send(const light_cmd_t *cmd)
{
    if (queue == NULL || xQueueSend(queue, cmd, 0) != pdTRUE) {
        ESP_LOGW(TAG, "light busy: dropped %s", kind_name(cmd->kind));
    }
}
