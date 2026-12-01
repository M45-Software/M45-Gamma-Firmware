#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 1
#define ESP_ERR_TIMEOUT 2
#define ESP_RETURN_ON_ERROR(call, ...) do { int result_ = (call); if (result_ != ESP_OK) return result_; } while (0)
typedef int esp_err_t;

#include "dimensions.inc"

static uint16_t pixels[COLOR_LCD_WIDTH * COLOR_LCD_DMA_ROWS];
static uint16_t display[COLOR_LCD_HEIGHT][COLOR_LCD_WIDTH];
static unsigned transfers;
static bool dma_busy;

static esp_err_t wait_for_transfer(void) { return dma_busy ? ESP_ERR_TIMEOUT : ESP_OK; }

static esp_err_t draw_rows(int x, int y, int width, int rows)
{
    assert(x == 32 && width == 256 && rows == 16);
    assert(y == 53 + (int)transfers * rows && y + rows <= COLOR_LCD_HEIGHT);
    ++transfers;
    for (int row = 0; row < rows; ++row) {
        memcpy(display[y + row] + x, pixels + row * width, width * sizeof(uint16_t));
    }
    return ESP_OK;
}

#include "draw.inc"
#define m45_color_display_draw_mono draw_mono_unlocked

int main(void)
{
    uint8_t frame[128 * 4] = {0};
    frame[0] = 1;
    frame[3 * 128 + 127] = 0x80;
    assert(m45_color_display_draw_mono(frame, 128, 32, false) == ESP_OK && transfers == 4);
    assert(display[53][32] == UINT16_MAX && display[54][33] == UINT16_MAX);
    assert(display[53][34] == 0 && display[55][32] == 0);
    assert(display[115][286] == UINT16_MAX && display[116][287] == UINT16_MAX);
    assert(display[116][288] == 0 && display[117][287] == 0);
    transfers = 0;
    assert(m45_color_display_draw_mono(frame, 128, 32, true) == ESP_OK && transfers == 4);
    assert(display[53][32] == 0 && display[53][34] == UINT16_MAX);
    assert(display[116][287] == 0 && display[116][285] == UINT16_MAX);
    pixels[0] = 123;
    dma_busy = true;
    assert(m45_color_display_draw_mono(frame, 128, 32, false) == ESP_ERR_TIMEOUT && pixels[0] == 123);
    assert(m45_color_display_draw_mono(frame, 0, 32, false) == ESP_ERR_INVALID_ARG);
    assert(m45_color_display_draw_mono(frame, 128, 31, false) == ESP_ERR_INVALID_ARG);
    puts("ST7789 placement, pixel scaling, inversion, and DMA buffer ownership passed.");
}
