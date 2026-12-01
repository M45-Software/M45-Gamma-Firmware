#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "m45_ota_image.h"

#define TABLE_OFFSET 0x8000
#define APP_OFFSET 0x10000

typedef struct {
    const uint8_t *bytes;
    size_t size;
    size_t position;
} upload_t;

static esp_err_t memory_read(void *context, uint8_t *buffer, size_t size)
{
    upload_t *upload = context;
    if (size > upload->size - upload->position) {
        return ESP_FAIL;
    }
    memcpy(buffer, upload->bytes + upload->position, size);
    upload->position += size;
    return ESP_OK;
}

static esp_err_t file_read(void *context, uint8_t *buffer, size_t size)
{
    return fread(buffer, 1, size, context) == size ? ESP_OK : ESP_FAIL;
}

static void check_generated_package(const char *ota_path, const char *factory_path)
{
    FILE *ota = fopen(ota_path, "rb");
    FILE *factory = fopen(factory_path, "rb");
    assert(ota && factory);
    assert(fseek(ota, 0, SEEK_END) == 0 && fseek(factory, 0, SEEK_END) == 0);
    const long ota_size = ftell(ota);
    const long factory_size = ftell(factory);
    assert(ota_size >= M45_OTA_APP_PREFIX_SIZE && ota_size <= 3 * 1024 * 1024);
    assert(factory_size > 9 * 1024 * 1024 && factory_size <= 16 * 1024 * 1024);
    rewind(ota);
    rewind(factory);

    uint8_t ota_buffer[M45_OTA_IMAGE_BUFFER_SIZE], factory_buffer[M45_OTA_IMAGE_BUFFER_SIZE];
    m45_ota_image_t raw, merged;
    assert(m45_ota_image_read_prefix((size_t)ota_size, file_read, ota, ota_buffer, &raw) == ESP_OK);
    assert(m45_ota_image_read_prefix((size_t)factory_size, file_read, factory, factory_buffer,
                                     &merged) == ESP_OK);
    assert(!raw.factory && raw.app_size == (size_t)ota_size);
    assert(merged.factory && merged.app_size >= raw.app_size);
    assert(ftell(factory) == APP_OFFSET + M45_OTA_APP_PREFIX_SIZE);
    assert(memcmp(ota_buffer, factory_buffer, M45_OTA_APP_PREFIX_SIZE) == 0);

    size_t remaining = raw.app_size - M45_OTA_APP_PREFIX_SIZE;
    while (remaining != 0) {
        const size_t chunk = remaining > sizeof(ota_buffer) ? sizeof(ota_buffer) : remaining;
        assert(file_read(ota, ota_buffer, chunk) == ESP_OK);
        assert(file_read(factory, factory_buffer, chunk) == ESP_OK);
        assert(memcmp(ota_buffer, factory_buffer, chunk) == 0);
        remaining -= chunk;
    }
    remaining = merged.app_size - raw.app_size;
    while (remaining != 0) {
        const size_t chunk = remaining > sizeof(factory_buffer) ? sizeof(factory_buffer) : remaining;
        assert(file_read(factory, factory_buffer, chunk) == ESP_OK);
        assert(m45_ota_image_padding_is_erased(factory_buffer, chunk));
        remaining -= chunk;
    }
    fclose(factory);
    fclose(ota);
}

int main(int argc, char **argv)
{
    static uint8_t bytes[APP_OFFSET + M45_OTA_APP_PREFIX_SIZE + 1];
    uint8_t buffer[M45_OTA_IMAGE_BUFFER_SIZE];
    const uint8_t desc_magic[] = {0x32, 0x54, 0xCD, 0xAB};
    const uint8_t entry[] = {0xAA, 0x50, 0, 0, 0, 0, 1, 0, 0, 0, 0x40, 0};
    memset(bytes, 0xFF, sizeof(bytes));
    bytes[0] = 0xE9;
    memcpy(bytes + M45_OTA_APP_DESC_OFFSET, desc_magic, sizeof(desc_magic));
    memcpy(bytes + TABLE_OFFSET, entry, sizeof(entry));

    // A raw upload may happen to contain a partition entry at the table offset.
    upload_t upload = {.bytes = bytes, .size = sizeof(bytes)};
    m45_ota_image_t image;
    assert(m45_ota_image_read_prefix(upload.size, memory_read, &upload, buffer, &image) == ESP_OK);
    assert(!image.factory && image.app_size == upload.size);
    assert(upload.position == M45_OTA_APP_PREFIX_SIZE);

    // A merged image starts with an E9 bootloader header and its own descriptor.
    memset(bytes + M45_OTA_APP_DESC_OFFSET, 0, sizeof(desc_magic));
    bytes[APP_OFFSET] = 0xE9;
    memcpy(bytes + APP_OFFSET + M45_OTA_APP_DESC_OFFSET, desc_magic, sizeof(desc_magic));
    upload.position = 0;
    assert(m45_ota_image_read_prefix(upload.size, memory_read, &upload, buffer, &image) == ESP_OK);
    assert(image.factory && image.app_size == M45_OTA_APP_PREFIX_SIZE + 1);
    assert(upload.position == APP_OFFSET + M45_OTA_APP_PREFIX_SIZE);
    assert(buffer[0] == 0xE9 && buffer[M45_OTA_APP_DESC_OFFSET] == 0x32);

    bytes[TABLE_OFFSET + 7] = 0xFF;
    upload.position = 0;
    assert(m45_ota_image_read_prefix(upload.size, memory_read, &upload, buffer, &image) ==
           ESP_ERR_INVALID_SIZE);
    bytes[TABLE_OFFSET + 7] = 0;
    bytes[APP_OFFSET] = 0xFF;
    upload.position = 0;
    assert(m45_ota_image_read_prefix(upload.size, memory_read, &upload, buffer, &image) ==
           ESP_ERR_INVALID_RESPONSE);
    upload.position = 0;
    upload.size = APP_OFFSET;
    assert(m45_ota_image_read_prefix(sizeof(bytes), memory_read, &upload, buffer, &image) == ESP_FAIL);
    assert(m45_ota_image_padding_is_erased((const uint8_t[]){0xFF, 0xFF}, 2));
    assert(!m45_ota_image_padding_is_erased((const uint8_t[]){0xFF, 0xFE}, 2));

    assert(argc == 1 || (argc - 1) % 2 == 0);
    for (int i = 1; i + 1 < argc; i += 2) {
        check_generated_package(argv[i], argv[i + 1]);
    }
    if (argc == 1) {
        puts("OTA header detection, factory app range, and erased padding passed.");
    } else {
        printf("OTA parser verified %d matching OTA and factory image pairs.\n", (argc - 1) / 2);
    }
}
