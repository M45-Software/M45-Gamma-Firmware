#include <assert.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "asic_crc.h"
#include "m45_asic_driver.h"

#define ESP_LOGE(tag, ...) ((void)(tag))
#define pdMS_TO_TICKS(ms) (ms)

typedef struct {
    DeviceConfig DEVICE_CONFIG;
    struct { bm_job **active_jobs; } ASIC_TASK_MODULE;
    uint8_t *valid_jobs;
    pthread_mutex_t valid_jobs_lock;
} GlobalState;

static uint8_t frames[40][152];
static unsigned writes, delays;
static bool chip_present, read_failure;
static uint8_t response[9];
static uint64_t now_us = 50000;

int SERIAL_send(uint8_t *data, int length, bool debug)
{
    assert(!debug && writes < 40 && length >= 7 && length <= 152);
    assert(data[0] == 0x55 && data[1] == 0xAA && data[3] == length - 2);
    if (data[2] == 0x21) {
        const uint16_t expected_crc = crc16_false(data + 2, length - 4);
        assert(data[length - 2] == (expected_crc >> 8) && data[length - 1] == (expected_crc & 0xFF));
    } else {
        assert(data[length - 1] == crc5(data + 2, length - 3));
    }
    memcpy(frames[writes++], data, length);
    return length;
}
int count_asic_chips(uint16_t chips, uint16_t id, int length,
                     void (*query)(void *), void (*event)(void *, bool), void *context)
{
    assert(chips == 1 && id == 0x1397 && length == 9 && event != NULL);
    query(context);
    return chip_present ? 1 : 0;
}
void bitaxe_gamma602_log_read_retry(GlobalState *state, const char *message)
{
    (void)state;
    (void)message;
}
void get_difficulty_mask(double difficulty, uint8_t *out)
{
    assert(difficulty == 256);
    memcpy(out, (const uint8_t[]){0, 0x14, 0, 0, 0, 0xFF}, 6);
}
void vTaskDelay(unsigned time_ms) { delays += time_ms; }
void pll_get_parameters(float target, uint16_t fb_min, uint16_t fb_max, uint8_t *feedback,
                        uint8_t *ref, uint8_t *d1, uint8_t *d2, float *actual)
{
    assert(target == 425 && fb_min == 60 && fb_max == 200);
    *feedback = 68; *ref = 1; *d1 = 4; *d2 = 1; *actual = 425;
}
void do_frequency_transition(void *context, set_hash_frequency_fn setter)
{
    (void)context;
    assert(setter(425) == 425);
}
void free_bm_job(bm_job *job) { (void)job; assert(false); }
esp_err_t receive_work(uint8_t *buffer, int size, uint64_t *timestamp)
{
    assert(size == 9);
    memcpy(buffer, response, sizeof(response));
    *timestamp = now_us;
    return read_failure ? ESP_FAIL : ESP_OK;
}

#include "driver.inc"
#include "version.inc"

int main(void)
{
    bm_job *jobs[M45_ASIC_JOB_SLOTS] = {0};
    uint8_t valid[M45_ASIC_JOB_SLOTS] = {0};
    GlobalState state = {
        .DEVICE_CONFIG.family = {.asic_count = 1, .asic.difficulty = 256},
        .ASIC_TASK_MODULE.active_jobs = jobs, .valid_jobs = valid,
        .valid_jobs_lock = PTHREAD_MUTEX_INITIALIZER,
    };
    const m45_asic_driver_t *driver = &m45_bm1397_driver;
    assert(driver->uses_software_midstates && !driver->set_nonce_space && !driver->set_version_mask);
    assert(driver->init(&state) == 0 && writes == 1 && frames[0][2] == 0x52);
    chip_present = true;
    assert(driver->init(&state) == 1 && writes == 16 && delays == 70);
    assert(frames[2][2] == 0x53 && frames[3][2] == 0x40);
    assert(memcmp(frames[14] + 4, (const uint8_t[]){0, 0x08, 0x40, 68, 1, 0x41}, 6) == 0);
    assert(driver->set_max_baud() == 3125000 && frames[16][5] == 0x18 && frames[16][8] == 0x60);
    driver->poll_registers(1);
    assert(frames[17][2] == 0x42 && frames[17][5] == 0x04 && frames[18][5] == 0x4C);

    bm_job job = {.num_midstates = 4, .version = 0x20002000, .version_mask = 0x6000};
    job.merkle_root[0] = 0x9A;
    job.midstate[0] = 0x11; job.midstate1[0] = 0x22;
    job.midstate2[0] = 0x33; job.midstate3[0] = 0x44;
    driver->send_work(&state, &job);
    assert(valid[4] && jobs[4] == &job && frames[19][3] == 150);
    assert(frames[19][4] == 4 && frames[19][5] == 4 && frames[19][18] == 0x9A);
    assert(frames[19][22] == 0x11 && frames[19][54] == 0x22 &&
           frames[19][86] == 0x33 && frames[19][118] == 0x44);
    bm_job single = {.num_midstates = 1};
    driver->send_work(&state, &single);
    assert(jobs[8] == &single && frames[20][5] == 1);
    for (unsigned i = 54; i < 150; ++i) assert(frames[20][i] == 0);

    memcpy(response, (const uint8_t[]){0xAA, 0x55, 0x10, 0x20, 0x30, 0x40, 0, 6, 0x80}, 9);
    task_result *reply = driver->receive_result(&state);
    assert(reply && reply->job_id == 4 && reply->midstate_index == 2 && reply->nonce == 0x40302010);
    uint32_t rolled;
    assert(resolve_result_version(&job, reply, true, &rolled) && rolled == 0x20006000);
    assert(!resolve_result_version(&single, reply, true, &rolled));
    assert(driver->receive_result(&state) == NULL);
    response[7] = 7;
    reply = driver->receive_result(&state);
    assert(reply && resolve_result_version(&job, reply, true, &rolled) && rolled == 0x20000000);
    assert(increment_bitmask(0x20002000, 0xA000) == 0x20008000);
    assert(increment_bitmask(0x2000A000, 0xA000) == 0x20000000);
    response[7] = 0x86;
    assert(driver->receive_result(&state) == NULL);
    response[7] = 0x04; response[8] = 0;
    reply = driver->receive_result(&state);
    assert(reply && reply->register_type == REGISTER_HASHRATE && reply->value == 0x10203040);
    response[7] = 0xFF;
    assert(driver->receive_result(&state) == NULL);
    read_failure = true;
    assert(driver->receive_result(&state) == NULL);
    puts("BM1397 setup, midstate job framing, nonce recovery and telemetry passed.");
}
