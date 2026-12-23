#include "display.h"

#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_err.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define LCD_HOST SPI2_HOST
#define LCD_PIN_MOSI 11
#define LCD_PIN_CLK 12
#define LCD_PIN_CS 10
#define LCD_PIN_DC 8
#define LCD_PIN_RST 9
#define LCD_PIN_BACKLIGHT 7
#define LCD_WIDTH 240
#define LCD_HEIGHT 135
#define TEXT_SCALE 2

/*
 * The ST7789 has a 240 x 320 memory, while this board exposes a 240 x 135
 * landscape window within it. These are the offsets for that window after the
 * rotation below (swap XY + mirror X).
 */
#define LCD_X_GAP 40
#define LCD_Y_GAP 53

typedef struct {
    char character;
    uint8_t columns[5];
} glyph_t;

static const glyph_t glyphs[] = {
    {' ', {0x00, 0x00, 0x00, 0x00, 0x00}},
    {'/', {0x20, 0x10, 0x08, 0x04, 0x02}},
    {'0', {0x3e, 0x51, 0x49, 0x45, 0x3e}}, {'1', {0x00, 0x42, 0x7f, 0x40, 0x00}},
    {'2', {0x42, 0x61, 0x51, 0x49, 0x46}}, {'3', {0x21, 0x41, 0x45, 0x4b, 0x31}},
    {'4', {0x18, 0x14, 0x12, 0x7f, 0x10}}, {'5', {0x27, 0x45, 0x45, 0x45, 0x39}},
    {'6', {0x3c, 0x4a, 0x49, 0x49, 0x30}}, {'7', {0x01, 0x71, 0x09, 0x05, 0x03}},
    {'8', {0x36, 0x49, 0x49, 0x49, 0x36}}, {'9', {0x06, 0x49, 0x49, 0x29, 0x1e}},
    {'A', {0x7e, 0x11, 0x11, 0x11, 0x7e}}, {'B', {0x7f, 0x49, 0x49, 0x49, 0x36}},
    {'C', {0x3e, 0x41, 0x41, 0x41, 0x22}}, {'D', {0x7f, 0x41, 0x41, 0x22, 0x1c}},
    {'E', {0x7f, 0x49, 0x49, 0x49, 0x41}}, {'F', {0x7f, 0x09, 0x09, 0x09, 0x01}},
    {'G', {0x3e, 0x41, 0x49, 0x49, 0x7a}}, {'H', {0x7f, 0x08, 0x08, 0x08, 0x7f}},
    {'I', {0x00, 0x41, 0x7f, 0x41, 0x00}}, {'J', {0x20, 0x40, 0x41, 0x3f, 0x01}},
    {'K', {0x7f, 0x08, 0x14, 0x22, 0x41}}, {'L', {0x7f, 0x40, 0x40, 0x40, 0x40}},
    {'M', {0x7f, 0x02, 0x0c, 0x02, 0x7f}}, {'N', {0x7f, 0x04, 0x08, 0x10, 0x7f}},
    {'O', {0x3e, 0x41, 0x41, 0x41, 0x3e}}, {'P', {0x7f, 0x09, 0x09, 0x09, 0x06}},
    {'Q', {0x3e, 0x41, 0x51, 0x21, 0x5e}}, {'R', {0x7f, 0x09, 0x19, 0x29, 0x46}},
    {'S', {0x46, 0x49, 0x49, 0x49, 0x31}}, {'T', {0x01, 0x01, 0x7f, 0x01, 0x01}},
    {'U', {0x3f, 0x40, 0x40, 0x40, 0x3f}}, {'V', {0x1f, 0x20, 0x40, 0x20, 0x1f}},
    {'W', {0x7f, 0x20, 0x18, 0x20, 0x7f}}, {'X', {0x63, 0x14, 0x08, 0x14, 0x63}},
    {'Y', {0x03, 0x04, 0x78, 0x04, 0x03}}, {'Z', {0x61, 0x51, 0x49, 0x45, 0x43}},
};

static const char *TAG = "display";
static esp_lcd_panel_handle_t s_panel;
static SemaphoreHandle_t s_color_transfer_done;
static SemaphoreHandle_t s_display_lock;
static const char *s_connection_title;
static uint16_t s_line_buffer[LCD_WIDTH * 8];
static uint16_t s_glyph_buffer[5 * TEXT_SCALE * 7 * TEXT_SCALE];

/*
 * ESP-IDF sends pixel buffers asynchronously. Its ESP LCD documentation says
 * that a color buffer must not be recycled until on_color_trans_done fires.
 * Both buffers above are deliberately reused, so wait for that callback before
 * drawing the next stripe or glyph.
 */
static bool IRAM_ATTR color_transfer_complete(esp_lcd_panel_io_handle_t panel_io,
                                              esp_lcd_panel_io_event_data_t *event_data,
                                              void *user_ctx)
{
    (void)panel_io;
    (void)event_data;
    (void)user_ctx;
    BaseType_t task_woken = pdFALSE;
    xSemaphoreGiveFromISR(s_color_transfer_done, &task_woken);
    return task_woken == pdTRUE;
}

static void draw_bitmap_and_wait(int x_start, int y_start, int x_end, int y_end, const void *pixels)
{
    ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(s_panel, x_start, y_start, x_end, y_end, pixels));
    xSemaphoreTake(s_color_transfer_done, portMAX_DELAY);
}

static const glyph_t *find_glyph(char character)
{
    for (size_t index = 0; index < sizeof(glyphs) / sizeof(glyphs[0]); ++index) {
        if (glyphs[index].character == character) {
            return &glyphs[index];
        }
    }
    return &glyphs[0];
}

static void fill_screen(uint16_t color)
{
    memset(s_line_buffer, color == 0 ? 0x00 : 0xff, sizeof(s_line_buffer));
    for (int y = 0; y < LCD_HEIGHT; y += 8) {
        int bottom = y + 8 > LCD_HEIGHT ? LCD_HEIGHT : y + 8;
        draw_bitmap_and_wait(0, y, LCD_WIDTH, bottom, s_line_buffer);
    }
}

static void draw_character(int x, int y, char character)
{
    const glyph_t *glyph = find_glyph(character);
    const int width = 5 * TEXT_SCALE;
    const int height = 7 * TEXT_SCALE;
    for (int column = 0; column < 5; ++column) {
        for (int row = 0; row < 7; ++row) {
            bool on = glyph->columns[column] & (1 << row);
            for (int dx = 0; dx < TEXT_SCALE; ++dx) {
                for (int dy = 0; dy < TEXT_SCALE; ++dy) {
                    s_glyph_buffer[(row * TEXT_SCALE + dy) * width + column * TEXT_SCALE + dx] = on ? 0xffff : 0x0000;
                }
            }
        }
    }
    draw_bitmap_and_wait(x, y, x + width, y + height, s_glyph_buffer);
}

static void draw_line(int y, const char *text)
{
    // Fit "KEYBOARD DISCONNECTED" (21 glyphs) on the 240-pixel display.
    int x = 5;
    for (; *text && x + 5 * TEXT_SCALE < LCD_WIDTH; ++text) {
        char upper = *text >= 'a' && *text <= 'z' ? *text - ('a' - 'A') : *text;
        draw_character(x, y, upper);
        x += 5 * TEXT_SCALE + 1;
    }
}

void display_init(void)
{
    s_color_transfer_done = xSemaphoreCreateBinary();
    s_display_lock = xSemaphoreCreateMutex();
    assert(s_color_transfer_done != NULL);
    assert(s_display_lock != NULL);

    const spi_bus_config_t bus_config = {
        .sclk_io_num = LCD_PIN_CLK,
        .mosi_io_num = LCD_PIN_MOSI,
        .miso_io_num = GPIO_NUM_NC,
        .quadwp_io_num = GPIO_NUM_NC,
        .quadhd_io_num = GPIO_NUM_NC,
        .max_transfer_sz = LCD_WIDTH * 8 * sizeof(uint16_t),
    };
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_HOST, &bus_config, SPI_DMA_CH_AUTO));

    const esp_lcd_panel_io_spi_config_t io_config = {
        .dc_gpio_num = LCD_PIN_DC,
        .cs_gpio_num = LCD_PIN_CS,
        .pclk_hz = 40 * 1000 * 1000,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        // Waveshare's reference driver uses SPI mode 3 for this ST7789P3.
        .spi_mode = 3,
        .trans_queue_depth = 10,
        .on_color_trans_done = color_transfer_complete,
    };
    esp_lcd_panel_io_handle_t io_handle;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_config, &io_handle));

    const esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = LCD_PIN_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io_handle, &panel_config, &s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(s_panel, true));
    ESP_ERROR_CHECK(esp_lcd_panel_mirror(s_panel, true, false));
    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(s_panel, LCD_X_GAP, LCD_Y_GAP));
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(s_panel, true));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(s_panel, true));

    const gpio_config_t backlight = {
        .pin_bit_mask = BIT64(LCD_PIN_BACKLIGHT),
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_ERROR_CHECK(gpio_config(&backlight));
    gpio_set_level(LCD_PIN_BACKLIGHT, 1);
    ESP_LOGI(TAG, "LCD ready");
}

static void draw_status(const char *line_one, const char *line_two)
{
    fill_screen(0x0000);
    if (s_connection_title) {
        draw_line(15, s_connection_title);
    }
    draw_line(60, line_one);
    draw_line(100, line_two);
}

void display_show_connection(bool connected, bool has_owner)
{
    xSemaphoreTake(s_display_lock, portMAX_DELAY);
    s_connection_title = connected ? "KEYBOARD CONNECTED" : "KEYBOARD DISCONNECTED";
    draw_status(has_owner ? "OWNER PAIRED" : "HOLD TO PAIR", "");
    xSemaphoreGive(s_display_lock);
}

void display_show_status(const char *line_one, const char *line_two)
{
    xSemaphoreTake(s_display_lock, portMAX_DELAY);
    draw_status(line_one, line_two);
    xSemaphoreGive(s_display_lock);
}

void display_show_pairing_code(uint32_t code)
{
    char code_text[20];
    snprintf(code_text, sizeof(code_text), "CODE %06u", (unsigned)code);
    display_show_status("PAIR THIS MAC", code_text);
}
