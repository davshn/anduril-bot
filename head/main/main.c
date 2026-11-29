#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "head_link.h"

#define LCD_HOST     SPI2_HOST
#define PIN_CLK      40
#define PIN_MOSI     41
#define PIN_CS       39
#define PIN_DC       38
#define PIN_RST      42
#define PIN_BL       20
#define SIZE         240
#define DOT_Y        222
#define DOT_RADIUS   6
#define LISTENING    0x3B8BFF
#define SPEAKING     0x22B573
#define DIM_AFTER_US (15 * 1000 * 1000)
#define DIM_PERCENT  20

static const char *TAG = "head";

extern const uint8_t faces_start[] asm("_binary_faces_bin_start");
extern const uint8_t faces_end[] asm("_binary_faces_bin_end");

static esp_lcd_panel_handle_t panel;
static SemaphoreHandle_t sent;
static uint16_t *frame;

static bool on_sent(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *data, void *ctx)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(sent, &woken);
    return woken == pdTRUE;
}

static uint16_t color(uint32_t rgb)
{
    uint16_t c = ((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F);
    return (uint16_t)((c >> 8) | (c << 8));
}

static void backlight(int percent)
{
    ESP_ERROR_CHECK(ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 1023 * percent / 100));
    ESP_ERROR_CHECK(ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0));
}

static void face_init(void)
{
    ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = 5000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&timer));
    ledc_channel_config_t channel = {
        .gpio_num = PIN_BL,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0,
        .duty = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&channel));

    spi_bus_config_t bus = {
        .sclk_io_num = PIN_CLK,
        .mosi_io_num = PIN_MOSI,
        .miso_io_num = -1,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = SIZE * SIZE * 2,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_HOST, &bus, SPI_DMA_CH_AUTO));

    sent = xSemaphoreCreateBinary();
    esp_lcd_panel_io_handle_t io;
    esp_lcd_panel_io_spi_config_t io_config = {
        .dc_gpio_num = PIN_DC,
        .cs_gpio_num = PIN_CS,
        .pclk_hz = 20 * 1000 * 1000,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .spi_mode = 0,
        .trans_queue_depth = 10,
        .on_color_trans_done = on_sent,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_config, &io));

    esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = PIN_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &panel_config, &panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel, true));
    ESP_ERROR_CHECK(esp_lcd_panel_mirror(panel, false, true));
    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(panel, 0, 80));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel, true));

    frame = heap_caps_malloc(SIZE * SIZE * 2, MALLOC_CAP_DMA);
    assert(frame != NULL);
}

static const uint8_t *find_face(int stage, int pose, int *w, int *h, int *stride)
{
    int index = (stage - 1) * LINK_POSES + pose;
    const uint8_t *p = faces_start;
    for (int i = 0; p + 12 <= faces_end; i++) {
        *w = p[4] | p[5] << 8;
        *h = p[6] | p[7] << 8;
        *stride = p[8] | p[9] << 8;
        if (i == index) {
            return p + 12 + *stride * *h <= faces_end ? p + 12 : NULL;
        }
        p += 12 + *stride * *h;
    }
    return NULL;
}

static void draw_dot(const char *voice)
{
    uint32_t rgb = strcmp(voice, "listening") == 0 ? LISTENING : strcmp(voice, "speaking") == 0 ? SPEAKING : 0;
    if (rgb == 0) {
        return;
    }
    uint16_t c = color(rgb);
    for (int dy = -DOT_RADIUS; dy <= DOT_RADIUS; dy++) {
        for (int dx = -DOT_RADIUS; dx <= DOT_RADIUS; dx++) {
            if (dx * dx + dy * dy <= DOT_RADIUS * DOT_RADIUS) {
                frame[(DOT_Y + dy) * SIZE + SIZE / 2 + dx] = c;
            }
        }
    }
}

static void draw(const head_state_t *state, bool test)
{
    memset(frame, 0, SIZE * SIZE * 2);
    int pose = link_pose_index(state->pose);
    int w, h, stride;
    const uint8_t *pixels = pose < 0 ? NULL : find_face(state->stage, pose, &w, &h, &stride);
    if (pixels != NULL && w <= SIZE && h <= SIZE - 20) {
        int x0 = (SIZE - w) / 2;
        int y0 = (SIZE - h) / 2 - 10;
        for (int y = 0; y < h; y++) {
            memcpy(&frame[(y0 + y) * SIZE + x0], pixels + y * stride, w * 2);
        }
    } else {
        ESP_LOGE(TAG, "face stage %d pose %s not found in faces.bin", state->stage, state->pose);
    }
    draw_dot(state->voice);
    for (int y = 8; test && y < 28; y++) {
        for (int x = 8; x < 28; x++) {
            frame[y * SIZE + x] = color(0xFF0000);
        }
    }
    ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel, 0, 0, SIZE, SIZE, frame));
    xSemaphoreTake(sent, portMAX_DELAY);
}

static bool same(const head_state_t *a, const head_state_t *b)
{
    return strcmp(a->pose, b->pose) == 0 && a->stage == b->stage && strcmp(a->voice, b->voice) == 0;
}

void app_main(void)
{
    head_state_t state = {"parada", 1, "idle"};
    face_init();
    draw(&state, true);
    backlight(100);
    ESP_LOGI(TAG, "alignment check: red square must appear top-left in the cube");
    vTaskDelay(pdMS_TO_TICKS(3000));
    draw(&state, false);
    head_state_t shown = state;
    ESP_LOGI(TAG, "showing stage 1 pose parada");

    head_link_init();
    int64_t last_line = esp_timer_get_time();
    bool dim = false;
    while (true) {
        if (head_link_poll(&state, 200)) {
            last_line = esp_timer_get_time();
            if (dim) {
                backlight(100);
                dim = false;
                ESP_LOGI(TAG, "belly is back: full brightness");
            }
            if (!same(&state, &shown)) {
                draw(&state, false);
                shown = state;
                ESP_LOGI(TAG, "showing stage %d pose %s voice %s", state.stage, state.pose, state.voice);
            }
        } else if (!dim && esp_timer_get_time() - last_line > DIM_AFTER_US) {
            backlight(DIM_PERCENT);
            dim = true;
            ESP_LOGW(TAG, "no line from the belly for 15 s: dimmed to %d%%", DIM_PERCENT);
        }
    }
}
