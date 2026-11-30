#pragma once

#include "esp_err.h"
#include "m45_board_profile.h"

esp_err_t m45_aux_thermal_init(const DeviceConfig *board);
esp_err_t m45_aux_thermal_set_fan(const DeviceConfig *board, float percent);
esp_err_t m45_aux_thermal_read_fans(const DeviceConfig *board, uint16_t *first, uint16_t *second);
/* On a partial read the valid channel remains available for immediate thermal limits. */
esp_err_t m45_aux_thermal_read_temperature(const DeviceConfig *board, float *hottest_c);
