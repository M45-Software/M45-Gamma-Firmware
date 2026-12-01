#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

esp_err_t m45_color_display_init(bool flip);
esp_err_t m45_color_display_set_on(bool on);
esp_err_t m45_color_display_draw_mono(const uint8_t *frame, int width, int height, bool invert);
