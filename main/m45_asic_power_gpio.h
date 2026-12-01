#pragma once

#include "esp_err.h"
#include "m45_board_profile.h"

esp_err_t m45_asic_power_gpio_prepare(const DeviceConfig *board);
esp_err_t m45_asic_power_gpio_enable(const DeviceConfig *board);
esp_err_t m45_asic_power_gpio_disable(const DeviceConfig *board);
