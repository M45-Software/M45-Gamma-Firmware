#pragma once

#include <stdint.h>

#include "esp_err.h"
#include "m45_board_profile.h"

enum {
    M45_LEGACY_VIN = 1u << 0,
    M45_LEGACY_VCORE = 1u << 1,
    M45_LEGACY_CURRENT = 1u << 2,
    M45_LEGACY_POWER = 1u << 3,
};

typedef struct {
    unsigned valid;
    float vin_v;
    float core_v;
    float input_current_a;
    float input_power_w;
} m45_legacy_power_sample_t;

esp_err_t m45_legacy_power_prepare(const DeviceConfig *board);
esp_err_t m45_legacy_power_init(void);
esp_err_t m45_legacy_power_sample(m45_legacy_power_sample_t *sample);
esp_err_t m45_legacy_power_set_voltage(float volts);
esp_err_t m45_legacy_power_enable(const DeviceConfig *board);
esp_err_t m45_legacy_power_disable(const DeviceConfig *board);

/* Encode the DS4432U output-0 code for the upstream feedback network. */
bool m45_legacy_power_dac_code(float volts, uint8_t *code);
