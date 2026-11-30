/* EMC2103, EMC2302 and TMP1075 wiring/configuration adapted from
 * bitaxeorg/ESP-Miner v2.15.4 (GPL-3.0). */
#include "m45_aux_thermal.h"

#include <math.h>

#include "esp_check.h"
#include "i2c_bitaxe.h"

#define EMC2103_ADDR 0x2E
#define EMC2302_ADDR 0x2F
#define TMP1075_ADDR 0x4A
#define EMC_PRODUCT 0xFD
#define EMC2103_DUAL_PRODUCT 0x26
#define EMC2302_PRODUCT 0x36
#define EMC2103_CONFIG1 0x20
#define EMC2103_PWM_CONFIG 0x2A
#define EMC2103_PWM_BASE_FREQ 0x2B
#define EMC2103_FAN_SETTING 0x40
#define EMC2103_PWM_DIVIDE 0x41
#define EMC2103_FAN_CONFIG1 0x42
#define EMC2103_TACH_HIGH 0x4E
#define EMC2103_LUT_CONFIG1 0x50
#define EMC2103_DIODE1_TEMP_HIGH 0x02
#define EMC2103_DIODE1_IDEALITY 0x11
#define EMC2103_DIODE1_BETA 0x14
#define EMC2302_FAN1_SETTING 0x30
#define EMC2302_FAN1_CONFIG1 0x32
#define EMC2302_TACH1_HIGH 0x3E
#define EMC2302_FAN_REGISTER_STRIDE 0x10
#define EMC2302_RANGE_AND_CLOSED_LOOP 0xE0
#define TMP1075_TEMPERATURE 0x00

static const char *TAG = "aux_thermal";
static i2c_master_dev_handle_t fan_handle;
static i2c_master_dev_handle_t temp_handles[2];
static unsigned tach_multiplier = 1;

static esp_err_t read_fan_register(uint8_t reg, uint8_t *value)
{
    return i2c_bitaxe_register_read(fan_handle, reg, value, 1);
}

static esp_err_t write_fan_register(uint8_t reg, uint8_t value)
{
    return i2c_bitaxe_register_write_byte(fan_handle, reg, value);
}

static esp_err_t configure_emc2103(const DeviceConfig *board)
{
    ESP_RETURN_ON_ERROR(write_fan_register(EMC2103_CONFIG1, 0x00), TAG, "EMC2103 config");
    if (board->emc_direct_pwm) {
        ESP_RETURN_ON_ERROR(write_fan_register(EMC2103_LUT_CONFIG1, 0x00), TAG, "EMC2103 LUT");
        ESP_RETURN_ON_ERROR(write_fan_register(EMC2103_FAN_CONFIG1, 0x2B), TAG, "EMC2103 mode");
        ESP_RETURN_ON_ERROR(write_fan_register(EMC2103_PWM_BASE_FREQ, 0x00), TAG, "EMC2103 frequency");
        ESP_RETURN_ON_ERROR(write_fan_register(EMC2103_PWM_DIVIDE, 0x01), TAG, "EMC2103 divider");
    }
    ESP_RETURN_ON_ERROR(write_fan_register(EMC2103_PWM_CONFIG, board->emc_direct_pwm ? 0x10 : 0x00),
                        TAG, "EMC2103 PWM output");
    uint8_t config;
    ESP_RETURN_ON_ERROR(read_fan_register(EMC2103_FAN_CONFIG1, &config), TAG, "EMC2103 tach range");
    tach_multiplier = 1u << ((config >> 5) & 3);
    if (board->emc_ideality_factor != 0) {
        for (uint8_t diode = 0; diode < 2; ++diode) {
            ESP_RETURN_ON_ERROR(write_fan_register(EMC2103_DIODE1_IDEALITY + diode,
                                                   board->emc_ideality_factor), TAG, "diode ideality");
            ESP_RETURN_ON_ERROR(write_fan_register(EMC2103_DIODE1_BETA + diode,
                                                   board->emc_beta_compensation), TAG, "diode beta");
        }
    }
    return ESP_OK;
}

esp_err_t m45_aux_thermal_init(const DeviceConfig *board)
{
    const bool dual_fan = board->fan == M45_FAN_EMC2302;
    if (fan_handle == NULL) {
        ESP_RETURN_ON_ERROR(i2c_bitaxe_add_device(dual_fan ? EMC2302_ADDR : EMC2103_ADDR,
                                                 &fan_handle, dual_fan ? "EMC2302" : "EMC2103"),
                            TAG, "attach fan controller");
    }
    uint8_t product;
    ESP_RETURN_ON_ERROR(read_fan_register(EMC_PRODUCT, &product), TAG, "read fan controller ID");
    ESP_RETURN_ON_FALSE(product == (dual_fan ? EMC2302_PRODUCT : EMC2103_DUAL_PRODUCT),
                        ESP_ERR_INVALID_RESPONSE, TAG, "unexpected fan controller 0x%02x", product);
    if (!dual_fan) {
        return configure_emc2103(board);
    }

    for (uint8_t fan = 0; fan < 2; ++fan) {
        const uint8_t addr = EMC2302_FAN1_CONFIG1 + fan * EMC2302_FAN_REGISTER_STRIDE;
        uint8_t config;
        ESP_RETURN_ON_ERROR(read_fan_register(addr, &config), TAG, "EMC2302 fan config read");
        ESP_RETURN_ON_ERROR(write_fan_register(addr, config & ~EMC2302_RANGE_AND_CLOSED_LOOP),
                            TAG, "EMC2302 fan config write");
        if (temp_handles[fan] == NULL) {
            ESP_RETURN_ON_ERROR(i2c_bitaxe_add_device(TMP1075_ADDR + fan, &temp_handles[fan], "TMP1075"),
                                TAG, "attach TMP1075");
        }
    }
    tach_multiplier = 1;
    return ESP_OK;
}

esp_err_t m45_aux_thermal_set_fan(const DeviceConfig *board, float percent)
{
    const uint8_t duty = (uint8_t)lroundf(fminf(100.0f, fmaxf(0.0f, percent)) * 2.55f);
    if (board->fan == M45_FAN_EMC2302) {
        const esp_err_t first = write_fan_register(EMC2302_FAN1_SETTING, duty);
        const esp_err_t second = write_fan_register(EMC2302_FAN1_SETTING + EMC2302_FAN_REGISTER_STRIDE, duty);
        return first != ESP_OK ? first : second;
    }
    return write_fan_register(EMC2103_FAN_SETTING, duty);
}

static esp_err_t read_fan_rpm(uint8_t reg, uint16_t *rpm)
{
    uint8_t high, low;
    ESP_RETURN_ON_ERROR(read_fan_register(reg, &high), TAG, "read tach high byte");
    ESP_RETURN_ON_ERROR(read_fan_register(reg + 1, &low), TAG, "read tach low byte");
    const uint16_t count = ((uint16_t)high << 5) | (low >> 3);
    const uint32_t speed = count == 0 || count == 0x1FFF ? 0 : 3932160UL * tach_multiplier / count;
    *rpm = speed > UINT16_MAX ? UINT16_MAX : (uint16_t)speed;
    return ESP_OK;
}

esp_err_t m45_aux_thermal_read_fans(const DeviceConfig *board, uint16_t *first, uint16_t *second)
{
    *first = *second = 0;
    if (board->fan != M45_FAN_EMC2302) {
        return read_fan_rpm(EMC2103_TACH_HIGH, first);
    }
    const esp_err_t first_err = read_fan_rpm(EMC2302_TACH1_HIGH, first);
    const esp_err_t second_err = read_fan_rpm(EMC2302_TACH1_HIGH + EMC2302_FAN_REGISTER_STRIDE, second);
    return first_err != ESP_OK ? first_err : second_err;
}

static esp_err_t read_temperature(const DeviceConfig *board, unsigned index, float *temp_c)
{
    uint8_t bytes[2];
    if (board->tmp1075) {
        ESP_RETURN_ON_ERROR(i2c_bitaxe_register_read(temp_handles[index], TMP1075_TEMPERATURE,
                                                    bytes, sizeof(bytes)), TAG, "TMP1075 temperature");
    } else {
        const uint8_t reg = EMC2103_DIODE1_TEMP_HIGH + 2 * index;
        ESP_RETURN_ON_ERROR(read_fan_register(reg, &bytes[0]), TAG, "diode temperature high byte");
        ESP_RETURN_ON_ERROR(read_fan_register(reg + 1, &bytes[1]), TAG, "diode temperature low byte");
    }
    const uint16_t raw = ((uint16_t)bytes[0] << 8) | bytes[1];
    if (!board->tmp1075 && (raw & 0xFFE0u) == 0x8000u) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    const uint16_t mask = board->tmp1075 ? 0xFFF0u : 0xFFE0u;
    float temp = (int16_t)(raw & mask) / 256.0f;
    if (board->family.asic.model == M45_ASIC_BM1373) {
        temp = temp * 0.9613546f - 5.0858026f;
        if (index == 1) {
            temp -= 10.7f;
        }
    }
    *temp_c = temp;
    return ESP_OK;
}

esp_err_t m45_aux_thermal_read_temperature(const DeviceConfig *board, float *hottest_c)
{
    float first = NAN, second = NAN;
    const unsigned first_index = board->temp_flip ? 1 : 0;
    const esp_err_t first_err = read_temperature(board, first_index, &first);
    const esp_err_t second_err = read_temperature(board, 1 - first_index, &second);
    *hottest_c = fmaxf(first, second);
    return first_err != ESP_OK ? first_err : second_err;
}
