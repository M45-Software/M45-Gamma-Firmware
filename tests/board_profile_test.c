#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "m45_board_profile.h"
#include "m45_firmware_identity.h"

int main(void)
{
    static const char *const upstream_boards[] = {
        "2.2", "102", "0.11", "201", "202", "203", "204", "205", "207",
        "302", "303", "400", "401", "402", "403", "600", "601", "602",
        "603", "650", "701", "702", "801", "1201", "1300",
    };
    for (size_t i = 0; i < sizeof(upstream_boards) / sizeof(upstream_boards[0]); ++i) {
        const DeviceConfig *profile = m45_board_profile_find(upstream_boards[i]);
        assert(profile != NULL);
        assert(strcmp(profile->board_version, upstream_boards[i]) == 0);
        assert(m45_board_profile_resolve(NULL, upstream_boards[i], true) == profile);
        assert(m45_board_profile_resolve(upstream_boards[i], NULL, false) == profile);
        assert(m45_board_profile_matches_build(profile) ==
               (strcmp(upstream_boards[i], M45_FIRMWARE_BOARD_VERSION) == 0));
    }

    const DeviceConfig *build = m45_board_profile_default();
    assert(build == m45_board_profile_resolve(NULL, NULL, false));
    assert(build == m45_board_profile_resolve(M45_FIRMWARE_BOARD_VERSION,
                                              M45_FIRMWARE_BOARD_VERSION, true));
    const DeviceConfig *legacy = m45_board_profile_resolve(NULL, NULL, true);
    assert(legacy == m45_board_profile_find("602"));
    assert(m45_board_profile_matches_build(legacy) == (build == legacy));
    assert(m45_board_profile_resolve("602", "603", false) == NULL);
    assert(m45_board_profile_resolve("1300", "602", false) == NULL);
    assert(m45_board_profile_resolve("unknown", "602", false) == NULL);
    assert(m45_board_profile_resolve(NULL, "", false) == NULL);
    assert(m45_board_profile_resolve(NULL, "000", false) == NULL);
    assert(!m45_board_profile_matches_build(NULL));
    const bool uses_ina260 = build->family.asic.model == M45_ASIC_BM1397 ||
                             strcmp(build->board_version, "0.11") == 0 ||
                             (strcmp(build->board_version, "201") >= 0 &&
                              strcmp(build->board_version, "205") <= 0) ||
                             strcmp(build->board_version, "400") == 0 ||
                             strcmp(build->board_version, "401") == 0;
    assert(build->power == (uses_ina260 ? M45_POWER_DS4432U_INA260 : M45_POWER_TPS546));
    if (build->family.nominal_input_volts == 12) {
        assert(build->fan == (build->tmp1075 ? M45_FAN_EMC2302 : M45_FAN_EMC2103));
        assert(build->power_profile != NULL);
    } else {
        assert(build->fan == M45_FAN_EMC2101);
        assert(m45_board_power_profile(build)->vin_stop_high_mv == 5500);
    }
    const AsicConfig *max = &m45_board_profile_find("2.2")->family.asic;
    assert(max->model == M45_ASIC_BM1397 && max->hash_domains == 1);
    assert(max->stock_frequency_mhz == 425 && max->stock_voltage_mv == 1400);
    assert(max->clock_presets_mhz[max->clock_preset_count - 1] == 600);
    const DeviceConfig *duo = m45_board_profile_find("650");
    assert(duo->family.asic_count == 2);
    assert(duo->family.asic.stock_frequency_mhz == 400);
    assert(duo->family.asic.stock_voltage_mv == 1150);
    assert(duo->family.asic.clock_preset_count == 5);
    assert(duo->family.asic.clock_presets_mhz[0] == 350);
    assert(duo->family.asic.clock_presets_mhz[4] == 410);
    const DeviceConfig *ultra = m45_board_profile_find("207");
    assert(ultra->family.asic.model == M45_ASIC_BM1366);
    assert(ultra->family.asic.stock_frequency_mhz == 485);
    assert(ultra->family.asic.stock_voltage_mv == 1200);
    const DeviceConfig *supra = m45_board_profile_find("403");
    assert(supra->family.asic.model == M45_ASIC_BM1368);
    assert(supra->family.asic.stock_frequency_mhz == 490);
    assert(supra->family.asic.stock_voltage_mv == 1166);

    const DeviceConfig *legacy_ultra = m45_board_profile_find("204");
    assert(legacy_ultra->plug_sense && !legacy_ultra->asic_enable);
    assert(legacy_ultra->power == M45_POWER_DS4432U_INA260);
    assert(legacy_ultra->emc_internal_temp && legacy_ultra->temp_offset == 5);
    assert(legacy_ultra->input_power_limit_w == 25);
    assert(m45_board_profile_find("401")->input_power_limit_w == 40);
    const DeviceConfig *supra_hex = m45_board_profile_find("702");
    assert(supra_hex->family.asic_count == 6 && supra_hex->family.voltage_domains == 3);
    assert(supra_hex->family.nominal_input_volts == 12 && supra_hex->tmp1075);
    const m45_power_profile_t *hex_power = m45_board_power_profile(supra_hex);
    assert(hex_power->vin_stop_low_mv == 11000 && hex_power->vin_watch_low_mv == 11500);
    assert(hex_power->vin_stop_high_mv == 14800 && hex_power->tps_phases == 1);
    assert(hex_power->core_min_mv == 835 && hex_power->iout_fault_da == 300);
    const m45_power_profile_t *turbo_power = m45_board_power_profile(m45_board_profile_find("801"));
    assert(turbo_power->vin_stop_low_mv == 10500 && turbo_power->iout_fault_da == 550);
    assert(turbo_power->tps_phases == 2 && turbo_power->tps_compensation[3] == 0x21);
    const m45_power_profile_t *gamma_hex_power = m45_board_power_profile(m45_board_profile_find("1300"));
    assert(gamma_hex_power->tps_phases == 4 && gamma_hex_power->iout_fault_da == 1600);
    const DeviceConfig *naja = m45_board_profile_find("1201");
    assert(naja->pinout == M45_PINOUT_COLOR && naja->asic_enable_active_high);
    assert(naja->family.asic.model == M45_ASIC_BM1373 && naja->family.voltage_domains == 2);
    assert(naja->family.asic.init_attempts == 3 && naja->family.asic.domain_hashrate_multiplier == 2);
    assert(naja->family.asic.clock_presets_mhz[0] == 327 && naja->family.asic.clock_preset_count == 6);
    const DeviceConfig *gamma_hex = m45_board_profile_find("1300");
    assert(gamma_hex->pinout == M45_PINOUT_COLOR && gamma_hex->display_flip && gamma_hex->emc_direct_pwm);
    assert(gamma_hex->family.asic_count == 6 && gamma_hex->family.asic.stock_frequency_mhz == 690);

    puts("Board profile registry, identity matching, and backend gate passed.");
    return 0;
}
