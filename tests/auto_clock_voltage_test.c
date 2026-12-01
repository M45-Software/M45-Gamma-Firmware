#include <assert.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "m45_config.h"
#include "m45_auto_clock_voltage.h"
#include "m45_firmware_identity.h"
#include "m45_board_profile.h"
#define CONFIG_M45_BITAXE_ASIC_FREQUENCY_MHZ 525
#define CONFIG_M45_BITAXE_ASIC_VOLTAGE_MV 1150
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGD(...) ((void)0)
#define portENTER_CRITICAL(...) ((void)0)
#define portEXIT_CRITICAL(...) ((void)0)
#define pdMS_TO_TICKS(x) (x)
typedef unsigned TickType_t;
typedef struct {
    DeviceConfig DEVICE_CONFIG;
    struct {float actual_frequency;} POWER_MANAGEMENT_MODULE;
    struct {bool hardware_fault;} SYSTEM_MODULE;
} GlobalState;
typedef struct {
    bool input_meter;
    float read_vout, read_vin, read_iout, read_temp_c, input_current_a, input_power_w;
} bitaxe_gamma602_power_snapshot_t;
static TickType_t tick, g_auto_clock_next_tick;
static uint8_t g_auto_clock_up_dwell_ticks, g_auto_clock_down_dwell_ticks;
static uint16_t g_commanded_voltage_mv;
static m45_config_t config;
static m45_auto_clock_voltage_state_t g_auto_clock_voltage;
static struct {bool input_voltage_limited; char hold_reason[96];} g_auto_clock_status;
static bool startup_ready;
static unsigned calls;
static size_t strlcpy(char *dest, const char *src, size_t size) {
    snprintf(dest, size, "%s", src); return strlen(src);
}
const m45_config_t *m45_config_get(void) {return &config;}
static TickType_t xTaskGetTickCount(void) {return tick;}
static int64_t esp_timer_get_time(void) {return (int64_t)tick * 1000;}
static bool auto_clock_startup_gate_ready(const char **reason) {return startup_ready;}
static void bitaxe_fan_force_max_if_allowed(GlobalState *s, const char *r) {}
static esp_err_t auto_clock_apply_preset(GlobalState *s, const m45_config_t *c,
                                        uint16_t f, uint16_t b, uint16_t v) {
    if (g_auto_clock_voltage.limited) {
        assert(f <= s->POWER_MANAGEMENT_MODULE.actual_frequency);
        assert(v <= g_commanded_voltage_mv);
    }
    s->POWER_MANAGEMENT_MODULE.actual_frequency = f;
    g_commanded_voltage_mv = v;
    calls++;
    return ESP_OK;
}
/* CONTROLLER_UNDER_TEST */
static GlobalState state;
static bitaxe_gamma602_power_snapshot_t averaged, raw;
static void reset(unsigned frequency, unsigned millivolts) {
    config = (m45_config_t){.overclock_enabled=true, .auto_clock_enabled=true,
        .fan_override_enabled=true, .auto_clock_target_temp_c=62, .auto_clock_max_watts=40,
        .safety_asic_voltage_min_mv=700, .safety_asic_voltage_max_mv=1400,
        .safety_asic_temp_max_c=69, .safety_tps546_temp_expected_max_c=90,
        .safety_tps546_temp_max_c=110, .safety_iout_warn_deciamps=290,
        .safety_iout_fault_deciamps=330, .safety_input_voltage_min_mv=4800,
        .safety_input_voltage_expected_min_mv=4950};
    state = (GlobalState){.DEVICE_CONFIG = *m45_board_profile_default(),
        .POWER_MANAGEMENT_MODULE.actual_frequency=frequency};
    averaged = (bitaxe_gamma602_power_snapshot_t){.read_vout=millivolts/1000.0f, .read_iout=20,
        .read_vin=5.15f, .read_temp_c=70};
    raw = averaged;
    g_commanded_voltage_mv = millivolts;
    g_auto_clock_voltage = (m45_auto_clock_voltage_state_t){0};
    memset(&g_auto_clock_status, 0, sizeof(g_auto_clock_status));
    g_auto_clock_next_tick = 0;
    g_auto_clock_up_dwell_ticks = g_auto_clock_down_dwell_ticks = 0;
    tick = 100;
    calls = 0;
    startup_ready = true;
}
static void step(unsigned now, float temp) {
    tick = now;
    averaged.read_vout = g_commanded_voltage_mv / 1000.0f *
                         state.DEVICE_CONFIG.family.voltage_domains;
    assert(apply_auto_clock_control(&state, temp, temp, &averaged, raw.read_vin) == ESP_OK);
}
static void guard_tests(void) {
    m45_auto_clock_voltage_state_t s = {0};
    m45_auto_clock_voltage_result_t r;
    r = m45_auto_clock_voltage_update(&s, 5.15f, 5.15f, 4.8f, 4.95f, 0);
    assert(!r.limited && fabsf(r.guard_v - 5.0f) < 0.001f);
    r = m45_auto_clock_voltage_update(&s, 5.0f, 5.15f, 4.8f, 4.95f, 100);
    assert(r.limited && r.backoff);
    r = m45_auto_clock_voltage_update(&s, 4.99f, 5.15f, 4.8f, 4.95f, 350);
    assert(r.limited && !r.backoff);
    r = m45_auto_clock_voltage_update(&s, 5.15f, 5.0f, 4.8f, 4.95f, 1100);
    assert(r.limited && r.backoff);
    r = m45_auto_clock_voltage_update(&s, 5.05f, 5.05f, 4.8f, 4.95f, 2000);
    assert(r.limited && !r.backoff);
    r = m45_auto_clock_voltage_update(&s, 5.05f, 5.05f, 4.8f, 4.95f, 6999);
    assert(r.limited);
    r = m45_auto_clock_voltage_update(&s, 5.04f, 5.15f, 4.8f, 4.95f, 7000);
    assert(r.limited && !s.recovering);
    m45_auto_clock_voltage_update(&s, 5.05f, 5.05f, 4.8f, 4.95f, 8000);
    r = m45_auto_clock_voltage_update(&s, 5.05f, 5.05f, 4.8f, 4.95f, 13000);
    assert(!r.limited);
    r = m45_auto_clock_voltage_update(&s, 5.19f, 5.30f, 5.0f, 4.95f, 14000);
    assert(r.limited && fabsf(r.guard_v - 5.2f) < 0.001f);
    r = m45_auto_clock_voltage_update(&s, 5.29f, 5.30f, 4.8f, 5.3f, 15000);
    assert(r.limited && fabsf(r.guard_v - 5.3f) < 0.001f);
    const float invalid[] = {NAN, INFINITY, 0, -1};
    for (unsigned i = 0; i < sizeof(invalid)/sizeof(invalid[0]); i++) {
        r = m45_auto_clock_voltage_update(&s, invalid[i], 5.15f, 4.8f, 4.95f, 16000);
        assert(!r.valid && r.limited && !r.backoff);
        r = m45_auto_clock_voltage_update(&s, 5.15f, invalid[i], 4.8f, 4.95f, 16000);
        assert(!r.valid && r.limited && !r.backoff);
    }
}
static void duo_tests(void)
{
    const m45_config_t stock = {0};
    assert(m45_config_effective_asic_frequency_mhz(&stock) == 400);
    assert(m45_config_effective_asic_voltage_mv(&stock) == 1150);
    assert(auto_clock_preset_count() == 5);
    assert(auto_clock_preset_frequency(auto_clock_index_for_frequency(380)) == 380);
    assert(auto_clock_preset_frequency(auto_clock_index_for_frequency(1000)) == 410);
    assert(auto_clock_base_voltage_mv(350, 0) == 1150);
    assert(auto_clock_base_voltage_mv(410, -10) == 1140);

    reset(400, 1150);
    for (unsigned t = 100; t <= 40100; t += 5000) {
        step(t, 55);
        assert(state.POWER_MANAGEMENT_MODULE.actual_frequency <= 410);
    }
    assert(calls > 0 && state.POWER_MANAGEMENT_MODULE.actual_frequency == 410);
    raw.read_vin = 4.99f;
    step(40200, 55);
    assert(g_auto_clock_status.input_voltage_limited);
    assert(state.POWER_MANAGEMENT_MODULE.actual_frequency < 410);
}

static void legacy_tests(void)
{
    assert(m45_config_min_core_target_mv() == 990);
    reset(485, 1200);
    averaged.input_meter = true;
    averaged.read_iout = NAN;
    averaged.input_current_a = 4.70f;
    averaged.input_power_w = 24.80f;
    for (unsigned t = 100; t <= 15100; t += 5000) step(t, 55);
    assert(state.POWER_MANAGEMENT_MODULE.actual_frequency <= 485);
    raw.read_vin = 4.99f;
    step(15200, 55);
    assert(g_auto_clock_status.input_voltage_limited);
    assert(strstr(g_auto_clock_status.hold_reason, "INA260 VIN"));
    assert(state.POWER_MANAGEMENT_MODULE.actual_frequency < 485);
}

static void max_tests(void)
{
    const m45_config_t stock = {0};
    assert(m45_config_effective_asic_frequency_mhz(&stock) == 425);
    assert(m45_config_effective_asic_voltage_mv_for_temp(&stock, 55) == 1400);
    assert(m45_config_min_core_target_mv() == 1100);
    assert(m45_config_max_core_target_mv() == 1450);
    assert(m45_config_max_core_safety_mv() == 1500);
    assert(auto_clock_base_voltage_mv(600, 100) == 1450);
    assert(auto_clock_base_voltage_mv(400, -500) == 1100);
}

static void twelve_volt_tests(unsigned stock_mhz, unsigned stock_mv, unsigned stop_low_mv,
                              unsigned watch_low_mv, unsigned stop_high_mv,
                              unsigned min_core_mv, unsigned current_limit_da)
{
    assert(m45_config_stock_frequency_mhz() == stock_mhz);
    assert(m45_config_stock_voltage_mv() == stock_mv);
    reset(stock_mhz, stock_mv);
    set_default_safety_limits(&config);
    assert(config.safety_input_voltage_min_mv == stop_low_mv);
    assert(config.safety_input_voltage_expected_min_mv == watch_low_mv);
    assert(config.safety_input_voltage_expected_max_mv == 13200);
    assert(config.safety_input_voltage_max_mv == stop_high_mv);
    assert(config.safety_asic_voltage_min_mv == min_core_mv);
    assert(config.safety_iout_fault_deciamps == current_limit_da);
    averaged.read_vin = raw.read_vin = 12.05f;
    step(100, 60);
    assert(!g_auto_clock_status.input_voltage_limited);
    raw.read_vin = (watch_low_mv - 10) / 1000.0f;
    step(150, 60);
    assert(g_auto_clock_status.input_voltage_limited);
}

int main(void) {
    guard_tests();
    if (strcmp(M45_FIRMWARE_BOARD_VERSION, "650") == 0) {
        duo_tests();
        puts("Gamma Duo stock clock and board-specific Auto Clock tests passed");
        return 0;
    }
    if (strcmp(M45_FIRMWARE_BOARD_VERSION, "201") == 0) {
        legacy_tests();
        puts("Legacy Ultra input power ceiling and voltage guard tests passed");
        return 0;
    }
    if (strcmp(M45_FIRMWARE_BOARD_VERSION, "2.2") == 0) {
        max_tests();
        puts("Max stock tuning, clock presets and voltage bounds passed");
        return 0;
    }
    const struct {
        const char *board;
        unsigned stock_mhz, stock_mv, stop_low_mv, watch_low_mv, stop_high_mv, min_core_mv, limit_da;
    } twelve_volt_profiles[] = {
        {"303", 485, 1200, 11000, 11500, 14800, 835, 300},
        {"702", 490, 1166, 11000, 11500, 14800, 835, 300},
        {"801", 525, 1150, 10500, 11000, 14800, 1000, 550},
        {"1201", 327, 1000, 10500, 11000, 14000, 900, 550},
        {"1300", 690, 1200, 10500, 11000, 14000, 1000, 1600},
    };
    for (size_t i = 0; i < sizeof(twelve_volt_profiles) / sizeof(twelve_volt_profiles[0]); ++i) {
        if (strcmp(M45_FIRMWARE_BOARD_VERSION, twelve_volt_profiles[i].board) == 0) {
            twelve_volt_tests(twelve_volt_profiles[i].stock_mhz, twelve_volt_profiles[i].stock_mv,
                              twelve_volt_profiles[i].stop_low_mv, twelve_volt_profiles[i].watch_low_mv,
                              twelve_volt_profiles[i].stop_high_mv, twelve_volt_profiles[i].min_core_mv,
                              twelve_volt_profiles[i].limit_da);
            printf("12 V board %s stock limits and Auto Clock input guard passed\n",
                   twelve_volt_profiles[i].board);
            return 0;
        }
    }
    reset(850, 1150);
    for (unsigned t = 100; t <= 10100; t += 5000) step(t, 55);
    assert(calls > 0 && state.POWER_MANAGEMENT_MODULE.actual_frequency > 850);
    assert(!g_auto_clock_status.input_voltage_limited);

    reset(850, 1150);
    g_auto_clock_next_tick = 5100;
    raw.read_vin = 4.99f; // Fresh sag must bypass averaging and the five-second tick.
    step(100, 55);
    assert(state.POWER_MANAGEMENT_MODULE.actual_frequency == 775 && calls == 1);
    assert(g_auto_clock_status.input_voltage_limited);
    assert(strstr(g_auto_clock_status.hold_reason, "guard 5.000V"));
    step(350, 55);
    assert(calls == 1);
    step(1100, 55);
    assert(state.POWER_MANAGEMENT_MODULE.actual_frequency == 700 && calls == 2);
    raw.read_vin = averaged.read_vin = 5.02f;
    for (unsigned t = 2100; t < 20000; t += 1000) step(t, 55);
    assert(state.POWER_MANAGEMENT_MODULE.actual_frequency <= 700);
    assert(g_auto_clock_status.input_voltage_limited);
    raw.read_vin = averaged.read_vin = 5.05f;
    step(20100, 55);
    step(25099, 55);
    assert(g_auto_clock_status.input_voltage_limited);
    step(25100, 55);
    assert(!g_auto_clock_status.input_voltage_limited);
    assert(!strstr(g_auto_clock_status.hold_reason, "TPS VIN"));

    reset(600, 1065);
    raw.read_vin = 4.99f;
    step(100, 55);
    assert(state.POWER_MANAGEMENT_MODULE.actual_frequency == 500);
    assert(g_commanded_voltage_mv <= 1065); // Skip the 525 MHz / 1150 mV bump.

    reset(850, 1150);
    raw.read_vin = 4.99f;
    startup_ready = false;
    step(100, 62);
    assert(calls == 1 && g_auto_clock_status.input_voltage_limited);
    assert(strstr(g_auto_clock_status.hold_reason, "TPS VIN"));

    reset(850, 1150);
    config.safety_input_voltage_min_mv = 5000;
    raw.read_vin = averaged.read_vin = 5.19f;
    step(100, 55);
    assert(calls == 1 && strstr(g_auto_clock_status.hold_reason, "guard 5.200V"));

    reset(850, 1150);
    raw.read_vin = NAN;
    step(100, 55);
    assert(calls == 0 && g_auto_clock_status.input_voltage_limited);
    assert(strstr(g_auto_clock_status.hold_reason, "unavailable"));
    config.auto_clock_enabled = false;
    step(350, 55);
    assert(calls == 0 && !g_auto_clock_status.input_voltage_limited);

    reset(50, 870);
    raw.read_vin = 4.99f;
    step(100, 55);
    assert(state.POWER_MANAGEMENT_MODULE.actual_frequency == 50 && calls == 0);
    puts("Auto-clock voltage guard/controller tests passed");
}
