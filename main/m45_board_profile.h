#pragma once

#include <stdbool.h>
#include <stdint.h>

#define M45_ASIC_CLOCK_PRESET_MAX 16
#define M45_LEGACY_CORE_MIN_MV 990

typedef enum {
    M45_ASIC_BM1397,
    M45_ASIC_BM1366,
    M45_ASIC_BM1368,
    M45_ASIC_BM1370,
    M45_ASIC_BM1373,
} m45_asic_model_t;

typedef enum {
    M45_FAN_EMC2101,
    M45_FAN_EMC2103,
    M45_FAN_EMC2302,
} m45_fan_controller_t;

typedef enum {
    M45_POWER_DS4432U_INA260,
    M45_POWER_TPS546,
} m45_power_topology_t;

typedef enum {
    M45_PINOUT_ORIGINAL,
    M45_PINOUT_COLOR,
} m45_board_pinout_t;

typedef struct {
    m45_asic_model_t model;
    const char *name;
    uint16_t stock_frequency_mhz;
    uint16_t stock_voltage_mv;
    uint16_t difficulty;
    uint16_t core_count;
    uint16_t small_core_count;
    uint16_t default_asic_timeout;
    const uint16_t *clock_presets_mhz;
    uint8_t clock_preset_count;
    uint8_t hash_domains;
    uint8_t init_attempts;
    uint8_t domain_hashrate_multiplier;
} AsicConfig;

typedef struct {
    const char *name;
    AsicConfig asic;
    uint8_t asic_count;
    uint8_t voltage_domains;
    uint8_t nominal_input_volts;
} FamilyConfig;

typedef struct {
    uint16_t vin_stop_low_mv;
    uint16_t vin_watch_low_mv;
    uint16_t vin_watch_high_mv;
    uint16_t vin_stop_high_mv;
    uint16_t vin_stop_low_min_mv;
    uint16_t vin_stop_low_max_mv;
    uint16_t vin_stop_high_min_mv;
    uint16_t iout_warn_da;
    uint16_t iout_fault_da;
    uint16_t core_min_mv;
    uint8_t tps_phases;
    uint8_t tps_compensation[5];
} m45_power_profile_t;

typedef struct {
    const char *board_version;
    FamilyConfig family;
    m45_board_pinout_t pinout;
    m45_fan_controller_t fan;
    m45_power_topology_t power;
    bool plug_sense;
    bool asic_enable;
    bool asic_enable_active_high;
    bool emc_internal_temp;
    bool emc_direct_pwm;
    bool tmp1075;
    bool temp_flip;
    bool display_flip;
    uint8_t emc_ideality_factor;
    uint8_t emc_beta_compensation;
    int8_t temp_offset;
    uint16_t power_consumption_target;
    uint8_t input_power_limit_w;
    const m45_power_profile_t *power_profile;
} DeviceConfig;

const DeviceConfig *m45_board_profile_find(const char *board_version);
const DeviceConfig *m45_board_profile_default(void);
const m45_power_profile_t *m45_board_power_profile(const DeviceConfig *board);

/* NULL means no identity was recorded. Unbound legacy M45 installations
 * use the 602 profile. Blank installations use the selected build profile. */
const DeviceConfig *m45_board_profile_resolve(const char *recorded_board,
                                             const char *axeos_board,
                                             bool legacy_m45_config);
bool m45_board_profile_matches_build(const DeviceConfig *profile);
