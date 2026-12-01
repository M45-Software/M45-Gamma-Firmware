/* Bitaxe regulator enable and barrel-detect wiring from ESP-Miner v2.15.4. */
#include "m45_asic_power_gpio.h"

#include "driver/gpio.h"
#include "esp_check.h"

static const char *GPIO_TAG = "asic_power_gpio";

esp_err_t m45_asic_power_gpio_prepare(const DeviceConfig *board)
{
    if (board->plug_sense) {
        ESP_RETURN_ON_ERROR(gpio_set_direction(CONFIG_GPIO_PLUG_SENSE, GPIO_MODE_INPUT),
                            GPIO_TAG, "plug sense setup failed");
    }
    if (!board->asic_enable && !board->plug_sense) {
        return ESP_OK;
    }
    ESP_RETURN_ON_ERROR(gpio_set_level(CONFIG_GPIO_ASIC_ENABLE, !board->asic_enable_active_high),
                        GPIO_TAG, "regulator enable latch setup failed");
    return gpio_set_direction(CONFIG_GPIO_ASIC_ENABLE, GPIO_MODE_OUTPUT);
}

esp_err_t m45_asic_power_gpio_enable(const DeviceConfig *board)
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

esp_err_t m45_asic_power_gpio_disable(const DeviceConfig *board)
{
    if (!board->asic_enable) {
        return ESP_OK;
    }
    return gpio_set_level(CONFIG_GPIO_ASIC_ENABLE, !board->asic_enable_active_high);
}
