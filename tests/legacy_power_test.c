#include <assert.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "m45_legacy_power.h"

#define CONFIG_GPIO_ASIC_ENABLE 10
#define CONFIG_GPIO_PLUG_SENSE 12
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_RESPONSE 0x108
#define ESP_RETURN_ON_ERROR(call, tag, ...) do { \
    (void)(tag); esp_err_t result = (call); if (result != ESP_OK) return result; \
} while (0)
#define ESP_RETURN_ON_FALSE(ok, err, tag, ...) do { (void)(tag); if (!(ok)) return (err); } while (0)

enum { GPIO_MODE_INPUT, GPIO_MODE_OUTPUT };
enum { ADC_UNIT_1, ADC_CHANNEL_1, ADC_ATTEN_DB_12, ADC_BITWIDTH_DEFAULT };
typedef const void *i2c_master_dev_handle_t;
typedef const void *adc_oneshot_unit_handle_t;
typedef const void *adc_cali_handle_t;
typedef struct { int unit_id; } adc_oneshot_unit_init_cfg_t;
typedef struct { int atten, bitwidth; } adc_oneshot_chan_cfg_t;
typedef struct { int unit_id, chan, atten, bitwidth; } adc_cali_curve_fitting_config_t;
static const char dac_device, monitor_device, adc_device;
static unsigned gpio_writes;
static bool latch, output, plug_input, plug_present;
static bool active_high;
static bool bad_readback, bad_adc, bad_id, bad_calibration;
static unsigned bad_ina_reads;
static uint8_t dac_written;
static uint16_t vin_code = 4080, current_code = 3200, power_code = 2040;
static int core_mv = 1200;

static esp_err_t gpio_set_level(int pin, bool level)
{
    assert(pin == CONFIG_GPIO_ASIC_ENABLE);
    ++gpio_writes;
    latch = level;
    return ESP_OK;
}
static esp_err_t gpio_set_direction(int pin, int mode)
{
    if (pin == CONFIG_GPIO_ASIC_ENABLE) {
        assert(mode == GPIO_MODE_OUTPUT && latch != active_high && gpio_writes != 0);
        output = true;
    } else {
        assert(pin == CONFIG_GPIO_PLUG_SENSE && mode == GPIO_MODE_INPUT);
        plug_input = true;
    }
    return ESP_OK;
}
static int gpio_get_level(int pin)
{
    assert(pin == CONFIG_GPIO_PLUG_SENSE && plug_input);
    return plug_present;
}
static esp_err_t i2c_bitaxe_add_device(uint8_t address, i2c_master_dev_handle_t *device,
                                      const char *name)
{
    assert((address == 0x48 && strcmp(name, "DS4432U") == 0) ||
           (address == 0x40 && strcmp(name, "INA260") == 0));
    *device = address == 0x48 ? &dac_device : &monitor_device;
    return ESP_OK;
}
static esp_err_t i2c_bitaxe_register_write_byte(i2c_master_dev_handle_t device, uint8_t reg,
                                               uint8_t value)
{
    assert(device == &dac_device && reg == 0xF8);
    dac_written = value;
    return ESP_OK;
}
static esp_err_t i2c_bitaxe_register_read(i2c_master_dev_handle_t device, uint8_t reg,
                                         uint8_t *buf, size_t length)
{
    if (device == &dac_device) {
        assert(reg == 0xF8 && length == 1);
        buf[0] = bad_readback ? dac_written + 1 : dac_written;
        return ESP_OK;
    }
    assert(device == &monitor_device && length == 2);
    uint16_t value;
    switch (reg) {
    case 0x01: value = current_code; break;
    case 0x02: value = vin_code; break;
    case 0x03: value = power_code; break;
    case 0xFE: value = bad_id ? 0 : 0x5449; break;
    case 0xFF: value = 0x2271; break;
    default: assert(false); return ESP_FAIL;
    }
    if (reg == 0x01 && bad_ina_reads != 0) {
        --bad_ina_reads;
        return ESP_ERR_TIMEOUT;
    }
    buf[0] = value >> 8;
    buf[1] = value & 0xFF;
    return ESP_OK;
}
static esp_err_t adc_oneshot_new_unit(const adc_oneshot_unit_init_cfg_t *cfg,
                                      adc_oneshot_unit_handle_t *handle)
{
    assert(cfg->unit_id == ADC_UNIT_1);
    *handle = &adc_device;
    return ESP_OK;
}
static esp_err_t adc_oneshot_config_channel(adc_oneshot_unit_handle_t handle, int channel,
                                            const adc_oneshot_chan_cfg_t *cfg)
{
    assert(handle == &adc_device && channel == ADC_CHANNEL_1 && cfg->atten == ADC_ATTEN_DB_12);
    return ESP_OK;
}
static esp_err_t adc_cali_create_scheme_curve_fitting(const adc_cali_curve_fitting_config_t *cfg,
                                                      adc_cali_handle_t *handle)
{
    assert(cfg->chan == ADC_CHANNEL_1 && cfg->atten == ADC_ATTEN_DB_12);
    if (bad_calibration) {
        return ESP_FAIL;
    }
    *handle = &adc_device;
    return ESP_OK;
}
static void adc_oneshot_del_unit(adc_oneshot_unit_handle_t handle) { assert(handle == &adc_device); }
static esp_err_t adc_oneshot_read(adc_oneshot_unit_handle_t handle, int channel, int *raw)
{
    assert(handle == &adc_device && channel == ADC_CHANNEL_1);
    *raw = core_mv / 2;
    return bad_adc ? ESP_FAIL : ESP_OK;
}
static esp_err_t adc_cali_raw_to_voltage(adc_cali_handle_t handle, int raw, int *voltage)
{
    assert(handle == &adc_device);
    *voltage = raw * 2;
    return ESP_OK;
}

#include "driver.inc"

#define portENTER_CRITICAL(lock) ((void)(lock))
#define portEXIT_CRITICAL(lock) ((void)(lock))
#define pdMS_TO_TICKS(ms) (ms)
static int g_power_snapshot_lock;
static float g_telemetry_extrema;
static int64_t time_us;
static unsigned retry_logs;
static char fault[160];
typedef struct { DeviceConfig DEVICE_CONFIG; } GlobalState;
typedef struct {
    unsigned safety_input_voltage_min_mv, safety_input_voltage_max_mv;
    unsigned safety_asic_voltage_min_mv, safety_asic_voltage_max_mv;
} m45_config_t;
static int64_t esp_timer_get_time(void) { return time_us; }
static void vTaskDelay(unsigned ms) { time_us += (int64_t)ms * 1000; }
static void m45_telemetry_extrema_vin(float *dest, float vin) { *dest = vin; }
static void bitaxe_gamma602_log_read_retry(GlobalState *s, const char *reason)
{
    (void)s;
    assert(strstr(reason, retry_logs == 0 ? "retrying" : "recovered"));
    ++retry_logs;
}
static void safety_shutdownf(GlobalState *s, const char *format, ...)
{
    (void)s;
    va_list args;
    va_start(args, format);
    vsnprintf(fault, sizeof(fault), format, args);
    va_end(args);
}

#include "validation.inc"

int main(void)
{
    const DeviceConfig *switched = m45_board_profile_find("201");
    const DeviceConfig *barrel = m45_board_profile_find("204");
    assert(m45_asic_power_gpio_prepare(switched) == ESP_OK && latch && output);
    assert(m45_asic_power_gpio_enable(switched) == ESP_OK && !latch);
    assert(m45_asic_power_gpio_disable(switched) == ESP_OK && latch);
    assert(m45_asic_power_gpio_prepare(barrel) == ESP_OK && latch && plug_input);
    assert(m45_asic_power_gpio_enable(barrel) == ESP_ERR_INVALID_STATE && latch);
    plug_present = true;
    assert(m45_asic_power_gpio_enable(barrel) == ESP_OK && !latch);
    assert(m45_asic_power_gpio_disable(barrel) == ESP_OK && !latch);
    const DeviceConfig *color = m45_board_profile_find("1201");
    active_high = true;
    assert(m45_asic_power_gpio_prepare(color) == ESP_OK && !latch);
    assert(m45_asic_power_gpio_enable(color) == ESP_OK && latch);
    assert(m45_asic_power_gpio_disable(color) == ESP_OK && !latch);

    bad_id = true;
    assert(m45_legacy_power_init() == ESP_ERR_INVALID_RESPONSE);
    bad_id = false;
    bad_calibration = true;
    assert(m45_legacy_power_init() == ESP_FAIL);
    bad_calibration = false;
    assert(m45_legacy_power_init() == ESP_OK);
    uint8_t code;
    assert(m45_legacy_power_dac_code(0.990f, &code) && code == 0xFF);
    assert(!m45_legacy_power_dac_code(0.980f, &code));
    assert(!m45_legacy_power_dac_code(NAN, &code));
    assert(m45_legacy_power_set_voltage(1.2f) == ESP_OK && (dac_written & 0x80));
    bad_readback = true;
    assert(m45_legacy_power_set_voltage(1.2f) == ESP_ERR_INVALID_RESPONSE);
    m45_legacy_power_sample_t sample;
    assert(m45_legacy_power_sample(&sample) == ESP_OK);
    assert(fabsf(sample.vin_v - 5.1f) < 0.001f && fabsf(sample.core_v - 1.2f) < 0.001f);
    assert(fabsf(sample.input_current_a - 4.0f) < 0.001f);
    assert(fabsf(sample.input_power_w - 20.4f) < 0.001f);
    current_code = (uint16_t)-80;
    assert(m45_legacy_power_sample(&sample) == ESP_OK && sample.input_current_a == 0.0f);
    current_code = 3200;
    bad_adc = true;
    assert(m45_legacy_power_sample(&sample) == ESP_ERR_INVALID_RESPONSE);
    assert(sample.valid == (M45_LEGACY_VIN | M45_LEGACY_CURRENT | M45_LEGACY_POWER));
    bad_adc = false;

    GlobalState state = {.DEVICE_CONFIG = *switched};
    const m45_config_t config = {4800, 5500, 700, 1400};
    bad_ina_reads = 1;
    assert(capture_legacy_power(&state, &sample, LEGACY_RUNNING, &config) == ESP_OK);
    assert(time_us == 100000 && retry_logs == 2);
    assert(fabsf(g_telemetry_extrema - 5.1f) < 0.001f);
    bad_ina_reads = 1;
    vin_code = 3600;
    assert(capture_legacy_power(&state, &sample, LEGACY_SUPPLY_CHECK, &config) == ESP_FAIL);
    assert(time_us == 100000 && retry_logs == 2 && strstr(fault, "INA260 VIN"));
    vin_code = 4080;
    core_mv = 0;
    assert(capture_legacy_power(&state, &sample, LEGACY_CORE_SETTLING, &config) == ESP_OK);
    assert(capture_legacy_power(&state, &sample, LEGACY_RUNNING, &config) == ESP_FAIL);
    assert(strstr(fault, "ADC core voltage"));
    core_mv = 1200;
    bad_adc = true;
    time_us = retry_logs = 0;
    assert(capture_legacy_power(&state, &sample, LEGACY_RUNNING, &config) == ESP_FAIL);
    assert(retry_logs == 1 && time_us == 5000000 && strstr(fault, "5000ms"));
    puts("Legacy regulator sequencing, telemetry, read retries and hard faults passed.");
}
