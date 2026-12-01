#include "m45_board_profile.h"

#include <stddef.h>
#include <string.h>

#include "m45_firmware_identity.h"

/* Adapted from bitaxeorg/ESP-Miner v2.15.4, main/device_config.h (GPL-3.0). */
static const uint16_t gamma_duo_presets_mhz[] = {350, 375, 380, 400, 410};
static const uint16_t max_presets_mhz[] = {400, 425, 450, 475, 485, 500, 525, 550, 575, 600};
static const uint16_t ultra_presets_mhz[] = {400, 425, 450, 475, 485, 500, 525, 550, 575};
static const uint16_t supra_presets_mhz[] = {400, 425, 450, 475, 485, 490, 500, 525, 550, 575};
static const uint16_t gamma_hex_presets_mhz[] = {400, 490, 525, 550, 600, 625, 690};
static const uint16_t naja_presets_mhz[] = {327, 350, 375, 380, 400, 410};
#define PRESET_COUNT(presets) (sizeof(presets) / sizeof((presets)[0]))
_Static_assert(PRESET_COUNT(gamma_duo_presets_mhz) <= M45_ASIC_CLOCK_PRESET_MAX &&
               PRESET_COUNT(max_presets_mhz) <= M45_ASIC_CLOCK_PRESET_MAX &&
               PRESET_COUNT(ultra_presets_mhz) <= M45_ASIC_CLOCK_PRESET_MAX &&
               PRESET_COUNT(gamma_hex_presets_mhz) <= M45_ASIC_CLOCK_PRESET_MAX &&
               PRESET_COUNT(naja_presets_mhz) <= M45_ASIC_CLOCK_PRESET_MAX &&
               PRESET_COUNT(supra_presets_mhz) <= M45_ASIC_CLOCK_PRESET_MAX, "clock preset capacity");

static const AsicConfig ASIC_MAX = {
    M45_ASIC_BM1397, "BM1397", 425, 1400, 256, 168, 672, 20,
    max_presets_mhz, PRESET_COUNT(max_presets_mhz), 1, 1, 1
};
static const AsicConfig ASIC_ULTRA = {
    M45_ASIC_BM1366, "BM1366", 485, 1200, 256, 112, 894, 2000,
    ultra_presets_mhz, PRESET_COUNT(ultra_presets_mhz), 4, 1, 1
};
static const AsicConfig ASIC_SUPRA = {
    M45_ASIC_BM1368, "BM1368", 490, 1166, 256, 80, 1276, 500,
    supra_presets_mhz, PRESET_COUNT(supra_presets_mhz), 4, 1, 1
};
static const AsicConfig ASIC_GAMMA = {M45_ASIC_BM1370, "BM1370", 525, 1150, 256, 128, 2040, 500, NULL, 0, 4, 1, 1};
static const AsicConfig ASIC_GAMMA_DUO = {
    M45_ASIC_BM1370, "BM1370", 400, 1150, 256, 128, 2040, 500,
    gamma_duo_presets_mhz, PRESET_COUNT(gamma_duo_presets_mhz), 4, 1, 1
};
static const AsicConfig ASIC_GAMMA_HEX = {
    M45_ASIC_BM1370, "BM1370", 690, 1200, 256, 128, 2040, 500,
    gamma_hex_presets_mhz, PRESET_COUNT(gamma_hex_presets_mhz), 4, 1, 1
};
static const AsicConfig ASIC_NAJA_DUO = {
    M45_ASIC_BM1373, "BM1372/BM1373", 327, 1000, 256, 128, 6725, 500,
    naja_presets_mhz, PRESET_COUNT(naja_presets_mhz), 4, 3, 2
};

static const FamilyConfig FAMILY_MAX = {"Max", ASIC_MAX, 1, 1, 5};
static const FamilyConfig FAMILY_ULTRA = {"Ultra", ASIC_ULTRA, 1, 1, 5};
static const FamilyConfig FAMILY_HEX = {"Hex", ASIC_ULTRA, 6, 3, 12};
static const FamilyConfig FAMILY_SUPRA = {"Supra", ASIC_SUPRA, 1, 1, 5};
static const FamilyConfig FAMILY_GAMMA = {"Gamma", ASIC_GAMMA, 1, 1, 5};
static const FamilyConfig FAMILY_GAMMA_DUO = {"GammaDuo", ASIC_GAMMA_DUO, 2, 1, 5};
static const FamilyConfig FAMILY_SUPRA_HEX = {"SupraHex", ASIC_SUPRA, 6, 3, 12};
static const FamilyConfig FAMILY_GAMMA_TURBO = {"GammaTurbo", ASIC_GAMMA, 2, 1, 12};
static const FamilyConfig FAMILY_NAJA_DUO = {"NajaDuo", ASIC_NAJA_DUO, 2, 2, 12};
static const FamilyConfig FAMILY_GAMMA_HEX = {"GammaHex", ASIC_GAMMA_HEX, 6, 2, 12};

/* Twelve-volt thresholds, phase counts and compensation from ESP-Miner
 * v2.15.4, main/power/TPS546.c. Core minimums are expressed per domain. */
static const m45_power_profile_t POWER_5V = {
    .vin_stop_low_mv = 4800, .vin_watch_low_mv = 4950, .vin_watch_high_mv = 5400,
    .vin_stop_high_mv = 5500, .vin_stop_low_min_mv = 4500, .vin_stop_low_max_mv = 5200,
    .vin_stop_high_min_mv = 5000, .iout_warn_da = 290, .iout_fault_da = 330,
    .core_min_mv = 700, .tps_phases = 1,
};
#define POWER_12V(low, watch, high, warn_da, fault_da, core_min, phases) \
    .vin_stop_low_mv = low, .vin_watch_low_mv = watch, .vin_watch_high_mv = 13200, \
    .vin_stop_high_mv = high, .vin_stop_low_min_mv = low, .vin_stop_low_max_mv = 12000, \
    .vin_stop_high_min_mv = 12000, .iout_warn_da = warn_da, .iout_fault_da = fault_da, \
    .core_min_mv = core_min, .tps_phases = phases
static const m45_power_profile_t POWER_HEX = {
    POWER_12V(11000, 11500, 14800, 250, 300, 835, 1),
};
static const m45_power_profile_t POWER_GAMMA_TURBO = {
    POWER_12V(10500, 11000, 14800, 500, 550, 1000, 2),
    .tps_compensation = {0x12, 0x34, 0x42, 0x21, 0x04},
};
static const m45_power_profile_t POWER_NAJA_DUO = {
    POWER_12V(10500, 11000, 14000, 500, 550, 900, 2),
    .tps_compensation = {0x12, 0x34, 0x42, 0x25, 0x04},
};
static const m45_power_profile_t POWER_GAMMA_HEX = {
    POWER_12V(10500, 11000, 14000, 1500, 1600, 1000, 4),
    .tps_compensation = {0x02, 0x64, 0x82, 0x11, 0x06},
};

#define ORIGINAL_BOARD(version, board_family, fan_controller, power_topology, watts) \
    .board_version = version, .family = board_family, .pinout = M45_PINOUT_ORIGINAL, \
    .fan = fan_controller, .power = power_topology, .power_consumption_target = watts
#define LEGACY_MAX(version) \
    {ORIGINAL_BOARD(version, FAMILY_MAX, M45_FAN_EMC2101, M45_POWER_DS4432U_INA260, 12), \
     .plug_sense = true, .asic_enable = true, .input_power_limit_w = 25}
#define LEGACY_ULTRA(version, enable_pin) \
    {ORIGINAL_BOARD(version, FAMILY_ULTRA, M45_FAN_EMC2101, M45_POWER_DS4432U_INA260, 12), \
     .plug_sense = true, .asic_enable = enable_pin, .emc_internal_temp = true, \
     .temp_offset = 5, .input_power_limit_w = 25}
#define LEGACY_SUPRA(version) \
    {ORIGINAL_BOARD(version, FAMILY_SUPRA, M45_FAN_EMC2101, M45_POWER_DS4432U_INA260, 12), \
     .plug_sense = true, .asic_enable = true, .emc_internal_temp = true, \
     .temp_offset = 5, .input_power_limit_w = 40}
#define HEX_BOARD(version, board_family, watts) \
    {ORIGINAL_BOARD(version, board_family, M45_FAN_EMC2302, M45_POWER_TPS546, watts), \
     .tmp1075 = true, .temp_offset = 10, .power_profile = &POWER_HEX}
#define GAMMA_BOARD(version, board_family, watts) \
    {ORIGINAL_BOARD(version, board_family, M45_FAN_EMC2101, M45_POWER_TPS546, watts), \
     .emc_ideality_factor = 0x24}

static const DeviceConfig boards[] = {
    LEGACY_MAX("2.2"),
    LEGACY_MAX("102"),
    LEGACY_ULTRA("0.11", true),
    LEGACY_ULTRA("201", true),
    LEGACY_ULTRA("202", true),
    LEGACY_ULTRA("203", true),
    LEGACY_ULTRA("204", false),
    LEGACY_ULTRA("205", true),
    {ORIGINAL_BOARD("207", FAMILY_ULTRA, M45_FAN_EMC2101, M45_POWER_TPS546, 12)},
    HEX_BOARD("302", FAMILY_HEX, 40),
    HEX_BOARD("303", FAMILY_HEX, 40),
    LEGACY_SUPRA("400"),
    LEGACY_SUPRA("401"),
    {ORIGINAL_BOARD("402", FAMILY_SUPRA, M45_FAN_EMC2101, M45_POWER_TPS546, 8)},
    {ORIGINAL_BOARD("403", FAMILY_SUPRA, M45_FAN_EMC2101, M45_POWER_TPS546, 8)},
    GAMMA_BOARD("600", FAMILY_GAMMA, 19),
    GAMMA_BOARD("601", FAMILY_GAMMA, 19),
    GAMMA_BOARD("602", FAMILY_GAMMA, 22),
    GAMMA_BOARD("603", FAMILY_GAMMA, 22),
    GAMMA_BOARD("650", FAMILY_GAMMA_DUO, 35),
    HEX_BOARD("701", FAMILY_SUPRA_HEX, 90),
    HEX_BOARD("702", FAMILY_SUPRA_HEX, 90),
    {ORIGINAL_BOARD("801", FAMILY_GAMMA_TURBO, M45_FAN_EMC2103, M45_POWER_TPS546, 36),
     .temp_flip = true, .power_profile = &POWER_GAMMA_TURBO},
    {.board_version = "1201", .family = FAMILY_NAJA_DUO, .pinout = M45_PINOUT_COLOR,
     .fan = M45_FAN_EMC2103, .power = M45_POWER_TPS546, .asic_enable = true,
     .asic_enable_active_high = true, .emc_ideality_factor = 0x17,
     .emc_beta_compensation = 0x10, .power_consumption_target = 50,
     .power_profile = &POWER_NAJA_DUO},
    {.board_version = "1300", .family = FAMILY_GAMMA_HEX, .pinout = M45_PINOUT_COLOR,
     .fan = M45_FAN_EMC2103, .power = M45_POWER_TPS546, .asic_enable = true,
     .asic_enable_active_high = true, .emc_direct_pwm = true, .temp_flip = true,
     .display_flip = true, .power_consumption_target = 140, .power_profile = &POWER_GAMMA_HEX},
};

const m45_power_profile_t *m45_board_power_profile(const DeviceConfig *board)
{
    return board != NULL && board->power_profile != NULL ? board->power_profile : &POWER_5V;
}

const DeviceConfig *m45_board_profile_find(const char *board_version)
{
    if (board_version != NULL) {
        for (size_t i = 0; i < sizeof(boards) / sizeof(boards[0]); ++i) {
            if (strcmp(board_version, boards[i].board_version) == 0) {
                return &boards[i];
            }
        }
    }
    return NULL;
}

const DeviceConfig *m45_board_profile_default(void)
{
    return m45_board_profile_find(M45_FIRMWARE_BOARD_VERSION);
}

const DeviceConfig *m45_board_profile_resolve(const char *recorded_board,
                                             const char *axeos_board,
                                             bool legacy_m45_config)
{
    if (recorded_board != NULL && axeos_board != NULL &&
        strcmp(recorded_board, axeos_board) != 0) {
        return NULL;
    }
    if (axeos_board != NULL) {
        return m45_board_profile_find(axeos_board);
    }
    if (recorded_board != NULL) {
        return m45_board_profile_find(recorded_board);
    }
    return legacy_m45_config ? m45_board_profile_find(M45_LEGACY_BOARD_VERSION)
                             : m45_board_profile_default();
}

bool m45_board_profile_matches_build(const DeviceConfig *profile)
{
    return profile != NULL && profile == m45_board_profile_default();
}
