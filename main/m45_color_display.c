/* ST7789 wiring and panel settings from bitaxeorg/ESP-Miner v2.15.4 (GPL-3.0). */
#include "m45_color_display.h"

#include <string.h>

#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_io_i80.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define COLOR_LCD_WIDTH 320
#define COLOR_LCD_HEIGHT 170
#define COLOR_LCD_DMA_ROWS 16
#define COLOR_LCD_DMA_BYTES (COLOR_LCD_WIDTH * COLOR_LCD_DMA_ROWS * sizeof(uint16_t))
#define COLOR_LCD_CLOCK_HZ 4000000
#define COLOR_LCD_DMA_TIMEOUT_MS 100
#define COLOR_LCD_RD GPIO_NUM_9
#define COLOR_LCD_POWER GPIO_NUM_15
#define COLOR_LCD_WR GPIO_NUM_8
#define COLOR_LCD_CS GPIO_NUM_6
#define COLOR_LCD_DC GPIO_NUM_7
#define COLOR_LCD_RESET GPIO_NUM_5
#define COLOR_LCD_BACKLIGHT GPIO_NUM_38

static const char *TAG = "color_display";
static esp_lcd_i80_bus_handle_t bus;
static esp_lcd_panel_io_handle_t io;
static esp_lcd_panel_handle_t panel;
static SemaphoreHandle_t transfer_done;
static SemaphoreHandle_t display_lock;
static bool transfer_pending;
static uint16_t *pixels;

static bool on_transfer_done(esp_lcd_panel_io_handle_t handle,
                             esp_lcd_panel_io_event_data_t *event, void *context)
{
    (void)handle;
    (void)event;
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR((SemaphoreHandle_t)context, &woken);
    return woken == pdTRUE;
}

static esp_err_t wait_for_transfer(void)
{
    if (!transfer_pending) {
        return ESP_OK;
    }
    if (xSemaphoreTake(transfer_done, pdMS_TO_TICKS(COLOR_LCD_DMA_TIMEOUT_MS)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    transfer_pending = false;
    return ESP_OK;
}

static esp_err_t draw_rows(int x, int y, int width, int rows)
{
    ESP_RETURN_ON_ERROR(esp_lcd_panel_draw_bitmap(panel, x, y, x + width, y + rows, pixels),
                        TAG, "queue color frame failed");
    transfer_pending = true;
    return wait_for_transfer();
}

static esp_err_t init_panel(bool flip)
{
    const gpio_config_t gpio = {
        .pin_bit_mask = (1ULL << COLOR_LCD_BACKLIGHT) | (1ULL << COLOR_LCD_RD) | (1ULL << COLOR_LCD_POWER),
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&gpio), TAG, "LCD output pins failed");
    ESP_RETURN_ON_ERROR(gpio_set_level(COLOR_LCD_RD, 1), TAG, "LCD read pin failed");
    ESP_RETURN_ON_ERROR(gpio_set_level(COLOR_LCD_BACKLIGHT, 0), TAG, "LCD backlight off failed");
    ESP_RETURN_ON_ERROR(gpio_set_level(COLOR_LCD_POWER, 1), TAG, "LCD power on failed");

    const esp_lcd_i80_bus_config_t bus_config = {
        .dc_gpio_num = COLOR_LCD_DC,
        .wr_gpio_num = COLOR_LCD_WR,
        .clk_src = LCD_CLK_SRC_DEFAULT,
        .data_gpio_nums = {39, 40, 41, 42, 45, 46, 47, 48},
        .bus_width = 8,
        .max_transfer_bytes = COLOR_LCD_DMA_BYTES,
        .dma_burst_size = 64,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_i80_bus(&bus_config, &bus), TAG, "LCD bus failed");
    transfer_done = xSemaphoreCreateBinary();
    ESP_RETURN_ON_FALSE(transfer_done != NULL, ESP_ERR_NO_MEM, TAG, "LCD transfer semaphore missing");
    display_lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(display_lock != NULL, ESP_ERR_NO_MEM, TAG, "LCD lock missing");
    pixels = heap_caps_aligned_alloc(64, COLOR_LCD_DMA_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    ESP_RETURN_ON_FALSE(pixels != NULL, ESP_ERR_NO_MEM, TAG, "LCD framebuffer missing");
    const esp_lcd_panel_io_i80_config_t io_config = {
        .cs_gpio_num = COLOR_LCD_CS,
        .pclk_hz = COLOR_LCD_CLOCK_HZ,
        .trans_queue_depth = 1,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .dc_levels = {.dc_data_level = 1},
        .on_color_trans_done = on_transfer_done,
        .user_ctx = transfer_done,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i80(bus, &io_config, &io), TAG, "LCD panel I/O failed");
    const esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = COLOR_LCD_RESET,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_st7789(io, &panel_config, &panel), TAG, "ST7789 attach failed");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(panel), TAG, "ST7789 reset failed");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(panel), TAG, "ST7789 init failed");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_invert_color(panel, true), TAG, "ST7789 polarity failed");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_swap_xy(panel, true), TAG, "ST7789 orientation failed");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_mirror(panel, flip, !flip), TAG, "ST7789 mirror failed");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_set_gap(panel, 0, 35), TAG, "ST7789 offset failed");

    memset(pixels, 0, COLOR_LCD_DMA_BYTES);
    for (int y = 0; y < COLOR_LCD_HEIGHT; y += COLOR_LCD_DMA_ROWS) {
        const int rows = COLOR_LCD_HEIGHT - y < COLOR_LCD_DMA_ROWS
            ? COLOR_LCD_HEIGHT - y : COLOR_LCD_DMA_ROWS;
        ESP_RETURN_ON_ERROR(draw_rows(0, y, COLOR_LCD_WIDTH, rows), TAG, "clear ST7789 failed");
    }
    return m45_color_display_set_on(true);
}

esp_err_t m45_color_display_init(bool flip)
{
    const esp_err_t err = init_panel(flip);
    if (err != ESP_OK) {
        if (panel != NULL) {
            esp_lcd_panel_del(panel);
            panel = NULL;
        }
        if (io != NULL) {
            esp_lcd_panel_io_del(io);
            io = NULL;
        }
        if (bus != NULL) {
            esp_lcd_del_i80_bus(bus);
            bus = NULL;
        }
        heap_caps_free(pixels);
        pixels = NULL;
        if (transfer_done != NULL) {
            vSemaphoreDelete(transfer_done);
            transfer_done = NULL;
        }
        if (display_lock != NULL) {
            vSemaphoreDelete(display_lock);
            display_lock = NULL;
        }
        transfer_pending = false;
        gpio_set_level(COLOR_LCD_BACKLIGHT, 0);
        gpio_set_level(COLOR_LCD_POWER, 0);
    }
    return err;
}

static esp_err_t set_on_unlocked(bool on)
{
    ESP_RETURN_ON_ERROR(wait_for_transfer(), TAG, "color frame still pending");
    if (!on) {
        ESP_RETURN_ON_ERROR(gpio_set_level(COLOR_LCD_BACKLIGHT, 0), TAG, "LCD backlight off failed");
    }
    ESP_RETURN_ON_ERROR(esp_lcd_panel_disp_on_off(panel, on), TAG, "ST7789 display command failed");
    return on ? gpio_set_level(COLOR_LCD_BACKLIGHT, 1) : ESP_OK;
}

esp_err_t m45_color_display_set_on(bool on)
{
    xSemaphoreTake(display_lock, portMAX_DELAY);
    const esp_err_t err = set_on_unlocked(on);
    xSemaphoreGive(display_lock);
    return err;
}

static esp_err_t draw_mono_unlocked(const uint8_t *frame, int width, int height, bool invert)
{
    if (frame == NULL || width <= 0 || width > COLOR_LCD_WIDTH || height <= 0 ||
        height > COLOR_LCD_HEIGHT || height % 8 != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    const int scale_x = COLOR_LCD_WIDTH / width;
    const int scale_y = COLOR_LCD_HEIGHT / height;
    const int scale = scale_x < scale_y ? scale_x : scale_y;
    const int frame_width = width * scale;
    const int frame_height = height * scale;
    const int left = (COLOR_LCD_WIDTH - frame_width) / 2;
    const int top = (COLOR_LCD_HEIGHT - frame_height) / 2;
    for (int y = 0; y < frame_height; y += COLOR_LCD_DMA_ROWS) {
        ESP_RETURN_ON_ERROR(wait_for_transfer(), TAG, "color frame still pending");
        const int rows = frame_height - y < COLOR_LCD_DMA_ROWS ? frame_height - y : COLOR_LCD_DMA_ROWS;
        for (int dy = 0; dy < rows; ++dy) {
            const int source_y = (y + dy) / scale;
            const uint8_t mask = 1u << (source_y % 8);
            const uint8_t *page = frame + source_y / 8 * width;
            uint16_t *line = pixels + dy * frame_width;
            for (int x = 0; x < width; ++x) {
                const uint16_t color = ((page[x] & mask) != 0) != invert ? UINT16_MAX : 0;
                for (int i = 0; i < scale; ++i) {
                    *line++ = color;
                }
            }
        }
        ESP_RETURN_ON_ERROR(draw_rows(left, top + y, frame_width, rows), TAG, "draw color frame failed");
    }
    return ESP_OK;
}

esp_err_t m45_color_display_draw_mono(const uint8_t *frame, int width, int height, bool invert)
{
    xSemaphoreTake(display_lock, portMAX_DELAY);
    const esp_err_t err = draw_mono_unlocked(frame, width, height, invert);
    xSemaphoreGive(display_lock);
    return err;
}
