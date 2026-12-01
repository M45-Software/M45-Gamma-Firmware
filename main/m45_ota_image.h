#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define M45_OTA_IMAGE_BUFFER_SIZE 4096
#define M45_OTA_APP_DESC_OFFSET 0x20
#define M45_OTA_APP_PREFIX_SIZE (M45_OTA_APP_DESC_OFFSET + 256)

typedef esp_err_t (*m45_ota_image_read_t)(void *context, uint8_t *buffer, size_t size);

typedef struct {
    size_t app_size;
    bool factory;
} m45_ota_image_t;

/* Read exactly through the application descriptor. Leave the application
 * prefix in buffer and the reader positioned at the next application byte. */
esp_err_t m45_ota_image_read_prefix(size_t upload_size, m45_ota_image_read_t read,
                                   void *context, uint8_t buffer[M45_OTA_IMAGE_BUFFER_SIZE],
                                   m45_ota_image_t *image);

bool m45_ota_image_padding_is_erased(const uint8_t *bytes, size_t size);
