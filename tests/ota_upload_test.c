#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "m45_ota_image.h"

#define ESP_ERR_TIMEOUT 6
#define ESP_ERR_INVALID_VERSION 7
#define HTTPD_SOCK_ERR_TIMEOUT -2
#define OTA_SIZE_UNKNOWN SIZE_MAX
#define M45_FIRMWARE_BOARD_VERSION "602"
#define M45_LEGACY_BOARD_VERSION "602"
#define M45_FIRMWARE_PROJECT_NAME "M45-Gamma-602"
#define M45_FIRMWARE_VERSION_PREFIX "cfg"
#define M45_FIRMWARE_CONFIG_EPOCH 1
#define tskIDLE_PRIORITY 0
#define pdPASS 1
#define pdMS_TO_TICKS(ms) (ms)
#define REBOOT_TASK_STACK_BYTES 8192
#define ESP_PARTITION_TYPE_DATA 1
#define ESP_PARTITION_SUBTYPE_DATA_SPIFFS 0x82

typedef struct {
    uint32_t magic_word;
    uint32_t reserved[3];
    char version[32];
    char project_name[32];
    uint8_t unused[176];
} esp_app_desc_t;

typedef struct {
    size_t content_len;
    size_t received;
    size_t available;
    unsigned status;
} httpd_req_t;

typedef struct { size_t size; } esp_partition_t;
typedef int esp_ota_handle_t;

static uint8_t input[0xF12000];
static const esp_partition_t slot = {.size = 0x300000};
static size_t written, source_offset;
static unsigned begins, aborts, boots, erases, www_lookups;
static uint64_t now;
static bool g_setup_ap_active, timeout_next;
static bool g_axeos_board_identity_present, hardware_identity_matches = true;

static bool request_has_bad_page_token(httpd_req_t *req) { return false; }
static bool m45_config_hardware_identity_allowed(void) { return hardware_identity_matches; }
static bool http_header_equals(httpd_req_t *req, const char *name, const char *value) { return false; }
static unsigned retained_axeos_partition_count(void) { return 1; }
static const esp_partition_t *select_ota_update_partition(bool preserve) { return &slot; }
static const esp_partition_t *esp_ota_get_next_update_partition(void *unused) { return &slot; }
static const esp_partition_t *esp_ota_get_running_partition(void) { return NULL; }
static const esp_partition_t *esp_partition_find_first(int type, int subtype, const char *label)
{
    ++www_lookups;
    return NULL;
}
static int esp_partition_erase_range(const esp_partition_t *part, size_t offset, size_t size)
{
    assert(0 && "unexpected SPIFFS erase");
    return ESP_FAIL;
}
static int esp_partition_write(const esp_partition_t *part, size_t offset, const void *data, size_t size)
{
    assert(0 && "unexpected SPIFFS write");
    return ESP_FAIL;
}
static int send_json_error(httpd_req_t *req, const char *status, const char *error)
{
    req->status = (unsigned)strtoul(status, NULL, 10);
    return ESP_OK;
}
static int send_page_token_reload(httpd_req_t *req) { return ESP_FAIL; }
static void set_no_store_headers(httpd_req_t *req) {}
static void httpd_resp_set_type(httpd_req_t *req, const char *type) {}
static int httpd_resp_sendstr(httpd_req_t *req, const char *body) { req->status = 200; return ESP_OK; }
static void strlcpy(char *dest, const char *src, size_t len) { snprintf(dest, len, "%s", src); }
static const char *esp_err_to_name(esp_err_t err) { return "mock"; }
static uint64_t http_now_us(void) { return ++now; }
static void vTaskDelay(unsigned ticks) {}
static void reboot_task(void *unused) {}
static int xTaskCreate(void (*task)(void *), const char *name, int stack, void *arg,
                       int priority, void *handle) { return pdPASS; }
static int nvs_flash_deinit(void) { return ESP_OK; }
static int nvs_flash_erase(void) { ++erases; return ESP_OK; }
#define ESP_LOGW(tag, ...) ((void)0)

static int httpd_req_recv(httpd_req_t *req, char *buffer, size_t size)
{
    if (timeout_next) {
        timeout_next = false;
        return HTTPD_SOCK_ERR_TIMEOUT;
    }
    size_t chunk = req->available - req->received;
    if (chunk > size) {
        chunk = size;
    }
    if (chunk > 53) {
        chunk = 53;
    }
    memcpy(buffer, input + req->received, chunk);
    req->received += chunk;
    return (int)chunk;
}

static esp_err_t esp_ota_begin(const esp_partition_t *part, size_t size, esp_ota_handle_t *handle)
{
    assert(part == &slot && ++begins == 1);
    *handle = 1;
    return ESP_OK;
}
static esp_err_t esp_ota_write(esp_ota_handle_t handle, const void *data, size_t size)
{
    assert(handle == 1 && begins == 1 && size <= slot.size - written);
    assert(memcmp(data, input + source_offset + written, size) == 0);
    written += size;
    return ESP_OK;
}
static void esp_ota_abort(esp_ota_handle_t handle) { assert(handle == 1); ++aborts; }
static esp_err_t esp_ota_end(esp_ota_handle_t handle) { assert(handle == 1 && !aborts); return ESP_OK; }
static esp_err_t esp_ota_set_boot_partition(const esp_partition_t *part)
{
    assert(part == &slot);
    ++boots;
    return ESP_OK;
}

/* UPLOAD_HANDLER_UNDER_TEST */

static void make_app(size_t offset, const char *project, const char *version)
{
    input[offset] = 0xE9;
    esp_app_desc_t desc = {.magic_word = 0xABCD5432};
    snprintf(desc.version, sizeof(desc.version), "%s", version);
    snprintf(desc.project_name, sizeof(desc.project_name), "%s", project);
    memcpy(input + offset + M45_OTA_APP_DESC_OFFSET, &desc, sizeof(desc));
}

static httpd_req_t upload(size_t app_offset, size_t size, size_t available, bool axeos)
{
    source_offset = app_offset;
    written = begins = aborts = boots = erases = now = 0;
    timeout_next = true;
    httpd_req_t req = {.content_len = size, .available = available};
    assert(ota_install_handler(&req, axeos) == ESP_OK);
    return req;
}

int main(void)
{
    make_app(0, M45_FIRMWARE_PROJECT_NAME, "cfg1-test");
    httpd_req_t req = upload(0, 2048, 2048, false);
    assert(req.status == 200 && begins == 1 && boots == 1 && written == 2048 && erases == 0);
    req = upload(0, 2048, 1000, false);
    assert(req.status == 500 && begins == 1 && aborts == 1 && boots == 0);
    req = upload(0, slot.size + 1, slot.size + 1, false);
    assert(req.status == 413 && begins == 0);
    make_app(0, M45_FIRMWARE_PROJECT_NAME, "no-epoch");
    req = upload(0, 2048, 2048, false);
    assert(req.status == 400 && begins == 0);
    make_app(0, "M45-Firmware", "legacy");
    req = upload(0, 2048, 2048, false);
    assert(req.status == 200 && boots == 1 && erases == 1);

    memset(input, 0xFF, sizeof(input));
    input[0] = 0xE9;
    const uint8_t entry[] = {0xAA, 0x50, 0, 0, 0, 0, 1, 0, 0, 0, 0x40, 0};
    memcpy(input + 0x8000, entry, sizeof(entry));
    make_app(0x10000, "M45-Board-603", "cfg1-test");
    req = upload(0x10000, sizeof(input), sizeof(input), false);
    assert(req.status == 400 && begins == 0 && boots == 0);
    make_app(0x10000, M45_FIRMWARE_PROJECT_NAME, "cfg1-test");
    req = upload(0x10000, sizeof(input), sizeof(input), false);
    assert(req.status == 200 && req.received == sizeof(input) && begins == 1 &&
           boots == 1 && aborts == 0 && written == slot.size);
    input[0x10000 + slot.size] = 0xFE;
    req = upload(0x10000, sizeof(input), sizeof(input), false);
    assert(req.status == 413 && begins == 1 && aborts == 1 && boots == 0);
    make_app(0, "esp-miner", "v2.15.4");
    req = upload(0, 2048, 2048, true);
    assert(req.status == 409 && req.received == 0 && begins == 0 && boots == 0);
    assert(axeos_www_install_handler(&req) == ESP_OK && req.status == 409 && www_lookups == 0);
    g_axeos_board_identity_present = true;
    hardware_identity_matches = false;
    req = upload(0, 2048, 2048, true);
    assert(req.status == 409 && req.received == 0 && begins == 0 && boots == 0);
    assert(axeos_www_install_handler(&req) == ESP_OK && req.status == 409 && www_lookups == 0);
    hardware_identity_matches = true;
    req = upload(0, 2048, 2048, true);
    assert(req.status == 200 && begins == 1 && boots == 1 && erases == 0);
    assert(axeos_www_install_handler(&req) == ESP_OK && www_lookups == 1);
    puts("OTA preflight rejects mismatched firmware and missing AxeOS board settings before flash writes.");
}
