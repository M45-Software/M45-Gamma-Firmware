#include "m45_ota_image.h"

#define FACTORY_TABLE_OFFSET 0x8000
#define FACTORY_TABLE_SIZE 0xC00
#define PARTITION_ENTRY_SIZE 32
#define APP_PARTITION_ALIGN 0x10000
#define ESP_IMAGE_MAGIC_BYTE 0xE9
#define APP_DESCRIPTOR_MAGIC 0xABCD5432

_Static_assert(M45_OTA_IMAGE_BUFFER_SIZE >= FACTORY_TABLE_SIZE &&
               M45_OTA_IMAGE_BUFFER_SIZE >= M45_OTA_APP_PREFIX_SIZE,
               "OTA scratch buffer must hold either prefix");

static uint32_t read_le32(const uint8_t *data)
{
    return (uint32_t)data[0] | ((uint32_t)data[1] << 8) |
           ((uint32_t)data[2] << 16) | ((uint32_t)data[3] << 24);
}

static bool app_header_valid(const uint8_t *buffer)
{
    return buffer[0] == ESP_IMAGE_MAGIC_BYTE &&
           read_le32(buffer + M45_OTA_APP_DESC_OFFSET) == APP_DESCRIPTOR_MAGIC;
}

static esp_err_t skip_bytes(m45_ota_image_read_t read, void *context,
                            uint8_t *buffer, size_t size)
{
    while (size != 0) {
        const size_t chunk = size > M45_OTA_IMAGE_BUFFER_SIZE ? M45_OTA_IMAGE_BUFFER_SIZE : size;
        const esp_err_t err = read(context, buffer, chunk);
        if (err != ESP_OK) {
            return err;
        }
        size -= chunk;
    }
    return ESP_OK;
}

static esp_err_t read_factory_app(size_t upload_size, const uint8_t *table,
                                  size_t *app_offset, size_t *app_size)
{
    for (size_t offset = 0; offset < FACTORY_TABLE_SIZE; offset += PARTITION_ENTRY_SIZE) {
        const uint8_t *entry = table + offset;
        if (entry[0] != 0xAA || entry[1] != 0x50) {
            break;
        }
        if (entry[2] != 0) {
            continue;
        }
        const size_t start = read_le32(entry + 4);
        const size_t length = read_le32(entry + 8);
        if (start < APP_PARTITION_ALIGN || start % APP_PARTITION_ALIGN != 0 ||
            start > upload_size - M45_OTA_APP_PREFIX_SIZE || length < M45_OTA_APP_PREFIX_SIZE) {
            return ESP_ERR_INVALID_SIZE;
        }
        *app_offset = start;
        *app_size = length > upload_size - start ? upload_size - start : length;
        return ESP_OK;
    }
    return ESP_ERR_INVALID_RESPONSE;
}

esp_err_t m45_ota_image_read_prefix(size_t upload_size, m45_ota_image_read_t read,
                                   void *context, uint8_t buffer[M45_OTA_IMAGE_BUFFER_SIZE],
                                   m45_ota_image_t *image)
{
    if (upload_size < M45_OTA_APP_PREFIX_SIZE) {
        return ESP_ERR_INVALID_SIZE;
    }
    esp_err_t err = read(context, buffer, M45_OTA_APP_PREFIX_SIZE);
    if (err != ESP_OK) {
        return err;
    }
    if (app_header_valid(buffer)) {
        *image = (m45_ota_image_t){.app_size = upload_size};
        return ESP_OK;
    }
    if (upload_size < FACTORY_TABLE_OFFSET + FACTORY_TABLE_SIZE) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    err = skip_bytes(read, context, buffer, FACTORY_TABLE_OFFSET - M45_OTA_APP_PREFIX_SIZE);
    if (err == ESP_OK) {
        err = read(context, buffer, FACTORY_TABLE_SIZE);
    }
    size_t app_offset = 0;
    size_t app_size = 0;
    if (err == ESP_OK) {
        err = read_factory_app(upload_size, buffer, &app_offset, &app_size);
    }
    if (err == ESP_OK) {
        err = skip_bytes(read, context, buffer, app_offset - FACTORY_TABLE_OFFSET - FACTORY_TABLE_SIZE);
    }
    if (err == ESP_OK) {
        err = read(context, buffer, M45_OTA_APP_PREFIX_SIZE);
    }
    if (err != ESP_OK) {
        return err;
    }
    if (!app_header_valid(buffer)) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    *image = (m45_ota_image_t){.app_size = app_size, .factory = true};
    return ESP_OK;
}

bool m45_ota_image_padding_is_erased(const uint8_t *bytes, size_t size)
{
    for (size_t i = 0; i < size; ++i) {
        if (bytes[i] != 0xFF) {
            return false;
        }
    }
    return true;
}
