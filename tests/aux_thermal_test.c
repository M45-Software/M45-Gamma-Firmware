#include <assert.h>
#include <stdio.h>
#include <string.h>

#define ESP_ERR_INVALID_RESPONSE 0x108
#include "../main/m45_aux_thermal.c"

static uint8_t registers[0x50][256];
static uint8_t fail_read_addr, fail_write_reg;
static unsigned second_fan_writes;

esp_err_t i2c_bitaxe_add_device(uint8_t addr, i2c_master_dev_handle_t *handle, const char *tag)
{
    assert(addr < 0x50 && tag != NULL && TAG != NULL);
    *handle = registers[addr];
    return ESP_OK;
}

esp_err_t i2c_bitaxe_register_read(i2c_master_dev_handle_t handle, uint8_t reg,
                                   uint8_t *data, size_t len)
{
    assert(handle != NULL && (size_t)reg + len <= 256);
    if (fail_read_addr != 0 && handle == registers[fail_read_addr]) {
        return ESP_ERR_TIMEOUT;
    }
    memcpy(data, (uint8_t *)handle + reg, len);
    return ESP_OK;
}

esp_err_t i2c_bitaxe_register_write_byte(i2c_master_dev_handle_t handle, uint8_t reg, uint8_t data)
{
    assert(handle != NULL);
    if (handle == registers[0x2F] && reg == 0x40) {
        ++second_fan_writes;
    }
    if (fail_write_reg != 0 && fail_write_reg == reg) {
        return ESP_FAIL;
    }
    ((uint8_t *)handle)[reg] = data;
    return ESP_OK;
}

int main(void)
{
    const DeviceConfig *hex = m45_board_profile_find("702");
    const DeviceConfig *turbo = m45_board_profile_find("801");
    const DeviceConfig *color = m45_board_profile_find("1300");
    assert(m45_aux_thermal_init(hex) == ESP_ERR_INVALID_RESPONSE);
    registers[0x2F][0xFD] = 0x36;
    registers[0x2F][0x32] = registers[0x2F][0x42] = 0xFF;
    assert(m45_aux_thermal_init(hex) == ESP_OK);
    assert(registers[0x2F][0x32] == 0x1F && registers[0x2F][0x42] == 0x1F);
    assert(m45_aux_thermal_set_fan(hex, 80) == ESP_OK);
    assert(registers[0x2F][0x30] == 204 && registers[0x2F][0x40] == 204);
    fail_write_reg = 0x30;
    assert(m45_aux_thermal_set_fan(hex, 100) == ESP_FAIL && second_fan_writes == 2);
    assert(registers[0x2F][0x40] == 255);
    fail_write_reg = 0;
    registers[0x2F][0x3E] = 0x40;
    registers[0x2F][0x3F] = 0x00;
    registers[0x2F][0x4E] = 0xFF;
    registers[0x2F][0x4F] = 0xF8;
    uint16_t first, second;
    assert(m45_aux_thermal_read_fans(hex, &first, &second) == ESP_OK);
    assert(first == 1920 && second == 0);
    registers[0x4A][0] = 60; registers[0x4A][1] = 0x10;
    registers[0x4B][0] = 63; registers[0x4B][1] = 0x20;
    float temp;
    assert(m45_aux_thermal_read_temperature(hex, &temp) == ESP_OK && temp == 63.125f);
    fail_read_addr = 0x4B;
    assert(m45_aux_thermal_read_temperature(hex, &temp) == ESP_ERR_TIMEOUT && temp == 60.0625f);
    fail_read_addr = 0;

    fan_handle = NULL;
    registers[0x2E][0xFD] = 0x26;
    registers[0x2E][0x42] = 0x2B;
    assert(m45_aux_thermal_init(turbo) == ESP_OK && registers[0x2E][0x2A] == 0);
    registers[0x2E][0x4E] = 0x80;
    assert(m45_aux_thermal_read_fans(turbo, &first, &second) == ESP_OK && first == 1920 && second == 0);
    registers[0x2E][0x02] = 54; registers[0x2E][0x03] = 0x20;
    registers[0x2E][0x04] = 75; registers[0x2E][0x05] = 0xA0;
    assert(m45_aux_thermal_read_temperature(turbo, &temp) == ESP_OK && temp == 75.625f);
    registers[0x2E][0x02] = 0x80; registers[0x2E][0x03] = 0;
    assert(m45_aux_thermal_read_temperature(turbo, &temp) == ESP_ERR_INVALID_RESPONSE && temp == 75.625f);
    assert(m45_aux_thermal_init(color) == ESP_OK && registers[0x2E][0x2A] == 0x10);
    assert(registers[0x2E][0x42] == 0x2B && registers[0x2E][0x41] == 1);
    puts("12 V fan setup, dual tach inputs, and hottest temperature passed.");
}
