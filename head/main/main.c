#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "driver/gpio.h"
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
#include "anduril.h"
#include "head_link.h"
#include "light.h"
#include "lyrics_view.h"
#include "nvs_flash.h"

#define LCD_HOST     SPI2_HOST
#define PIN_CLK      40
#define PIN_MOSI     41
#define PIN_CS       39
#define PIN_DC       38
#define PIN_RST      42
#define PIN_BL       20
#define PIN_BOOT     0
#define SIZE         ANDURIL_SCREEN
#define DOT_Y        18
#define DOT_RADIUS   6
#define LISTENING    0x3B8BFF
#define SPEAKING     0x22B573
#define DIM_AFTER_US (15 * 1000 * 1000)
#define DIM_PERCENT  20
#define DARK_POLL_MS 20
#define SQUARE_US    (10 * 1000 * 1000)

static const char *TAG = "head";

extern const uint8_t anduril_start[] asm("_binary_anduril_bin_start");
extern const uint8_t anduril_end[] asm("_binary_anduril_bin_end");
extern const uint8_t lyrics_font_start[] asm("_binary_lyrics_font_bin_start");
extern const uint8_t lyrics_font_end[] asm("_binary_lyrics_font_bin_end");

static esp_lcd_panel_handle_t panel;
static SemaphoreHandle_t sent;
static uint16_t *frame;
static lyrics_fonts_t fonts;
static bool fonts_ok;

_Static_assert(LYRICS_TEXT_MAX >= LINK_LYRIC_TEXT, "a lyric page must hold what the link carries");

// The lyrics on screen, laid out once per view: pages[page_now] is current and, while sliding,
// pages[page_now ^ 1] is the one that is leaving.
static lyrics_page_t pages[2];
static int page_now;
static lyrics_view_t page_kind = LYRICS_OFF;
static uint32_t page_views;
static bool sliding;
static int64_t slide_start;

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

static void boot_key_init(void)
{
    gpio_config_t key = {
        .pin_bit_mask = 1ULL << PIN_BOOT,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&key));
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

// Lays out the lyrics when the view changes, and starts the slide when the line that was
// waiting becomes the current one. A repeat of the view changes nothing; the next line arriving
// after its view only joins the page.
static void sync_lyrics(const head_state_t *state, int64_t now)
{
    if (!fonts_ok || state->lyrics == LYRICS_OFF) {
        page_kind = LYRICS_OFF;
        sliding = false;
        return;
    }
    bool note = state->lyrics == LYRICS_NOTE;
    if (page_kind == state->lyrics && page_views == state->lyrics_views) {
        if (strcmp(state->lyrics_next, pages[page_now].next) != 0) {
            lyrics_page_set(&fonts, note, state->lyrics_text, state->lyrics_next, &pages[page_now]);
        }
        return;
    }
    int old = page_now;
    page_now ^= 1;
    lyrics_page_set(&fonts, note, state->lyrics_text, state->lyrics_next, &pages[page_now]);
    sliding = page_kind != LYRICS_OFF && page_views != state->lyrics_views &&
              lyrics_page_follows(&pages[old], &pages[page_now]);
    slide_start = now;
    page_kind = state->lyrics;
    page_views = state->lyrics_views;
}

static void draw(const anduril_art_t *art, const head_state_t *state, int64_t now, uint32_t ms, bool test)
{
    if (fonts_ok && state->lyrics != LYRICS_OFF) {
        int64_t elapsed = (now - slide_start) / 1000;
        sliding = sliding && elapsed < LYRICS_SLIDE_MS;
        if (sliding) {
            lyrics_render_slide(&fonts, &pages[page_now ^ 1], &pages[page_now], (uint32_t)elapsed, ms, frame);
        } else {
            lyrics_render_page(&fonts, &pages[page_now], ms, frame);
        }
    } else {
        anduril_render(art, anduril_face_for_emotion(state->emotion), ms, frame);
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
    return strcmp(a->pose, b->pose) == 0 && a->stage == b->stage && strcmp(a->voice, b->voice) == 0 &&
           strcmp(a->emotion, b->emotion) == 0;
}

void app_main(void)
{
    anduril_art_t art;
    if (!anduril_load(&art, anduril_start, anduril_end - anduril_start)) {
        ESP_LOGE(TAG, "anduril.bin is malformed");
        return;
    }
    fonts_ok = lyrics_fonts_load(&fonts, lyrics_font_start, lyrics_font_end - lyrics_font_start);
    if (!fonts_ok) {
        ESP_LOGE(TAG, "lyrics_font.bin is malformed: lyrics will not show");
    }
    head_state_t state = {.pose = "parada", .stage = 1, .voice = "idle", .emotion = "neutral", .light = {LIGHT_NONE}};
    face_init();
    boot_key_init();
    draw(&art, &state, 0, 0, true);
    backlight(100);
    ESP_LOGI(TAG, "alignment check: red square must appear top-left in the cube");
    ESP_LOGI(TAG, "animating Anduril");

    head_link_init();
    esp_err_t nvs = nvs_flash_init();
    if (nvs == ESP_ERR_NVS_NO_FREE_PAGES || nvs == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS full or from another version: erasing it, the light key too");
        nvs = nvs_flash_erase();
        if (nvs == ESP_OK) {
            nvs = nvs_flash_init();
        }
    }
    if (nvs == ESP_OK) {
        light_init();
    } else {
        ESP_LOGE(TAG, "NVS failed (%s): the room light is off", esp_err_to_name(nvs));
    }
    ESP_LOGI(TAG, "free internal RAM %u bytes", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    head_state_t shown = state;
    int64_t start = esp_timer_get_time();
    int64_t last_line = start;
    int64_t square_until = start + SQUARE_US;
    bool dim = false;
    bool dark = false;
    int level = 100;
    bool was_pressed = false;
    for (;;) {
        bool got_line = false;
        while (head_link_poll(&state, 0)) {
            got_line = true;
            if (state.light.kind != LIGHT_NONE) {
                light_send(&state.light);
                state.light.kind = LIGHT_NONE;
            }
        }
        int64_t now = esp_timer_get_time();
        bool pressed = gpio_get_level(PIN_BOOT) == 0;
        if (pressed && !was_pressed) {
            if (state.screen_off && !dim) {
                head_link_send_wake();
                state.screen_off = false;
                ESP_LOGI(TAG, "BOOT pressed: asking the belly to light both screens");
            }
            square_until = now + SQUARE_US;
            last_line = now;
            dim = false;
            ESP_LOGI(TAG, "BOOT pressed: showing the alignment square");
        }
        was_pressed = pressed;
        if (got_line) {
            last_line = now;
            if (dim) {
                dim = false;
                ESP_LOGI(TAG, "belly is back: full brightness");
            }
            if (!same(&state, &shown)) {
                ESP_LOGI(TAG, "belly says stage %d pose %s voice %s emotion %s", state.stage, state.pose, state.voice,
                         state.emotion);
            }
            if (state.lyrics != shown.lyrics) {
                ESP_LOGI(TAG, "belly says lyrics %s", state.lyrics == LYRICS_LINE   ? "on"
                                                      : state.lyrics == LYRICS_NOTE ? "between lines"
                                                                                    : "off");
            }
            shown = state;
        } else if (!dim && now - last_line > DIM_AFTER_US) {
            dim = true;
            ESP_LOGW(TAG, "no line from the belly for 15 s: dimmed to %d%%%s", DIM_PERCENT,
                     state.lyrics != LYRICS_OFF ? ", Anduril instead of lyrics" : "");
            state.lyrics = LYRICS_OFF;
        }
        // A silent belly wins over its last "screens off": the dimmed face shows it is gone.
        bool want_dark = state.screen_off && !dim;
        if (want_dark != dark) {
            dark = want_dark;
            ESP_LOGI(TAG, "belly says screens %s", dark ? "off: no frames until they come back" : "on");
        }
        int want_level = dark ? 0 : dim ? DIM_PERCENT : 100;
        if (want_level != level) {
            backlight(want_level);
            level = want_level;
        }
        if (dark) {
            vTaskDelay(pdMS_TO_TICKS(DARK_POLL_MS));
            continue;
        }
        sync_lyrics(&state, now);
        draw(&art, &state, now, (uint32_t)((now - start) / 1000), now < square_until);
    }
}
