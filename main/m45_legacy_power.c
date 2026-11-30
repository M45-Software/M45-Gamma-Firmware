/* DS4432U feedback network, INA260 wiring and core ADC channel adapted from
 * bitaxeorg/ESP-Miner v2.15.4 (GPL-3.0).
 */
#include "m45_legacy_power.h"

#include <math.h>

#include "driver/gpio.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_check.h"
#include "i2c_bitaxe.h"

#define DS4432U_ADDR 0x48
#define DS4432U_OUTPUT0 0xF8
#define INA260_ADDR 0x40
#define INA260_CURRENT 0x01
#define INA260_VOLTAGE 0x02
#define INA260_POWER 0x03
#define INA260_MFG_ID 0xFE
#define INA260_DIE_ID 0xFF
#define VCORE_ADC_CHANNEL ADC_CHANNEL_1
#define VCORE_ADC_ATTEN ADC_ATTEN_DB_12

static const char *TAG = "legacy_power";
static i2c_master_dev_handle_t dac;
static i2c_master_dev_handle_t ina;
static adc_oneshot_unit_handle_t adc;
static adc_cali_handle_t calibration;

bool m45_legacy_power_dac_code(float volts, uint8_t *code)
{
    if (code == NULL || !isfinite(volts) || volts < 0.046f || volts > 2.39f) {
        return false;
    }
    const double change = ceil(fabs((0.6 / 3320.0 - (volts - 0.6) / 4750.0) *
                                    127.0 / 0.000098921));
    if (change > 127.0) {
        return false;
    }
    *code = (uint8_t)change | (volts < 1.451f ? 0x80 : 0);
    return true;
}

esp_err_t m45_legacy_power_prepare(const DeviceConfig *board)
{
    if (board->plug_sense) {
        ESP_RETURN_ON_ERROR(gpio_set_direction(CONFIG_GPIO_PLUG_SENSE, GPIO_MODE_INPUT),
                            TAG, "plug sense setup failed");
    }
    if (!board->asic_enable && !board->plug_sense) {
        return ESP_OK;
    }
    ESP_RETURN_ON_ERROR(gpio_set_level(CONFIG_GPIO_ASIC_ENABLE, !board->asic_enable_active_high),
                        TAG, "regulator enable latch setup failed");
    return gpio_set_direction(CONFIG_GPIO_ASIC_ENABLE, GPIO_MODE_OUTPUT);
}

static esp_err_t ina_read_u16(uint8_t reg, uint16_t *value)
{
    uint8_t bytes[2];
    const esp_err_t err = i2c_bitaxe_register_read(ina, reg, bytes, sizeof(bytes));
    if (err == ESP_OK) {
        *value = ((uint16_t)bytes[0] << 8) | bytes[1];
    }
    return err;
}

esp_err_t m45_legacy_power_init(void)
{
    if (dac == NULL) {
        ESP_RETURN_ON_ERROR(i2c_bitaxe_add_device(DS4432U_ADDR, &dac, "DS4432U"),
                            TAG, "DS4432U attach failed");
    }
    if (ina == NULL) {
        ESP_RETURN_ON_ERROR(i2c_bitaxe_add_device(INA260_ADDR, &ina, "INA260"),
                            TAG, "INA260 attach failed");
    }
    uint16_t manufacturer, die;
    ESP_RETURN_ON_ERROR(ina_read_u16(INA260_MFG_ID, &manufacturer), TAG, "INA260 ID read failed");
    ESP_RETURN_ON_ERROR(ina_read_u16(INA260_DIE_ID, &die), TAG, "INA260 die read failed");
    ESP_RETURN_ON_FALSE(manufacturer == 0x5449 && (die & 0xFFF0) == 0x2270,
                        ESP_ERR_INVALID_RESPONSE, TAG, "unexpected INA260 device");

    if (adc != NULL) {
        return ESP_OK;
    }
    const adc_oneshot_unit_init_cfg_t unit_cfg = {.unit_id = ADC_UNIT_1};
    ESP_RETURN_ON_ERROR(adc_oneshot_new_unit(&unit_cfg, &adc), TAG, "core ADC setup failed");
    const adc_oneshot_chan_cfg_t channel_cfg = {
        .atten = VCORE_ADC_ATTEN,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    esp_err_t err = adc_oneshot_config_channel(adc, VCORE_ADC_CHANNEL, &channel_cfg);
    if (err == ESP_OK) {
        const adc_cali_curve_fitting_config_t cal_cfg = {
            .unit_id = ADC_UNIT_1,
            .chan = VCORE_ADC_CHANNEL,
            .atten = VCORE_ADC_ATTEN,
            .bitwidth = ADC_BITWIDTH_DEFAULT,
        };
        err = adc_cali_create_scheme_curve_fitting(&cal_cfg, &calibration);
    }
    if (err != ESP_OK) {
        adc_oneshot_del_unit(adc);
        adc = NULL;
    }
    return err;
}

esp_err_t m45_legacy_power_sample(m45_legacy_power_sample_t *sample)
{
    *sample = (m45_legacy_power_sample_t){0};
    uint16_t value;
    if (ina_read_u16(INA260_VOLTAGE, &value) == ESP_OK) {
        sample->vin_v = value * 0.00125f;
        sample->valid |= M45_LEGACY_VIN;
    }
    if (ina_read_u16(INA260_CURRENT, &value) == ESP_OK) {
        sample->input_current_a = fmaxf(0.0f, (int16_t)value * 0.00125f);
        sample->valid |= M45_LEGACY_CURRENT;
    }
    if (ina_read_u16(INA260_POWER, &value) == ESP_OK) {
        sample->input_power_w = value * 0.01f;
        sample->valid |= M45_LEGACY_POWER;
    }
    int raw, mv;
    if (adc != NULL && adc_oneshot_read(adc, VCORE_ADC_CHANNEL, &raw) == ESP_OK &&
        adc_cali_raw_to_voltage(calibration, raw, &mv) == ESP_OK && mv >= 0) {
        sample->core_v = mv * 0.001f;
        sample->valid |= M45_LEGACY_VCORE;
    }
    const unsigned required = M45_LEGACY_VIN | M45_LEGACY_CURRENT | M45_LEGACY_POWER | M45_LEGACY_VCORE;
    return sample->valid == required ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
}

esp_err_t m45_legacy_power_set_voltage(float volts)
{
    uint8_t code, readback;
    if (!m45_legacy_power_dac_code(volts, &code)) {
        return ESP_ERR_INVALID_ARG;
    }
    ESP_RETURN_ON_ERROR(i2c_bitaxe_register_write_byte(dac, DS4432U_OUTPUT0, code),
                        TAG, "DS4432U voltage write failed");
    ESP_RETURN_ON_ERROR(i2c_bitaxe_register_read(dac, DS4432U_OUTPUT0, &readback, 1),
                        TAG, "DS4432U voltage readback failed");
    return readback == code ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
}

esp_err_t m45_legacy_power_enable(const DeviceConfig *board)
{
    if (!board->asic_enable) {
        if (!board->plug_sense) {
            return ESP_OK;
        }
        if (gpio_get_level(CONFIG_GPIO_PLUG_SENSE) == 0) {
            return ESP_ERR_INVALID_STATE;
        }
    }
    return gpio_set_level(CONFIG_GPIO_ASIC_ENABLE, board->asic_enable_active_high);
}

esp_err_t m45_legacy_power_disable(const DeviceConfig *board)
{
    if (!board->asic_enable) {
        return ESP_OK;
    }
    return gpio_set_level(CONFIG_GPIO_ASIC_ENABLE, !board->asic_enable_active_high);
}
