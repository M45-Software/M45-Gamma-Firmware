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
    struct { float frequency_value, actual_frequency; } POWER_MANAGEMENT_MODULE;
    struct { bm_job **active_jobs; } ASIC_TASK_MODULE;
    uint8_t *valid_jobs;
    pthread_mutex_t valid_jobs_lock;
} GlobalState;

static uint8_t requests[64][88];
static size_t lengths[64], writes;
static uint8_t response[11];
static uint16_t expected_chip_id;
static uint8_t expected_chips;
static bool chip_present;
static unsigned delay_ms;
static bm_job *freed_job;
static unsigned fast_baud, flushes;
static unsigned failed_reg_writes;

int SERIAL_send(uint8_t *data, int len, bool debug)
{
    assert(!debug && writes < 64 && len > 0 && len <= 88);
    assert(data[0] == 0x55 && data[1] == 0xAA);
    memcpy(requests[writes], data, len);
    lengths[writes++] = len;
    if (failed_reg_writes > 0 && data[2] == 0x51 && data[5] == 0x08) {
        --failed_reg_writes;
        return len - 1;
    }
    return len;
}

int count_asic_chips(uint16_t chips, uint16_t chip_id, int length,
                     void (*query)(void *), void (*event)(void *, bool), void *context)
{
    (void)event;
    assert(chips == expected_chips && chip_id == expected_chip_id && length == sizeof(response));
    query(context);
    const uint8_t expected_query[] = {0x55, 0xAA, 0x52, 0x05, 0, 0, 0x0A};
    assert(lengths[writes - 1] == sizeof(expected_query));
    assert(memcmp(requests[writes - 1], expected_query, sizeof(expected_query)) == 0);
    return chip_present ? chips : 0;
}

int count_asic_chips_with_alias(uint16_t chips, uint16_t chip_id, uint16_t alias, int length,
                               void (*query)(void *), void (*event)(void *, bool), void *context)
{
    (void)event;
    assert(chips == 2 && chip_id == 0x1372 && alias == 0x1373 && length == 9);
    query(context);
    return chip_present ? chips : 0;
}

esp_err_t SERIAL_set_baud(int baud)
{
    assert(baud == 3000000 && requests[writes - 1][5] == 0x28);
    fast_baud = (unsigned)baud;
    return ESP_OK;
}

void SERIAL_clear_buffer(void)
{
    assert(fast_baud == 3000000);
    ++flushes;
}

esp_err_t receive_work(uint8_t *data, int length, uint64_t *timestamp_us)
{
    assert(length == sizeof(response));
    memcpy(data, response, sizeof(response));
    *timestamp_us = 100;
    return ESP_OK;
}

int _next_power_of_two(int number)
{
    int power = 1;
    while (power < number) power *= 2;
    return power;
}

void get_difficulty_mask(double difficulty, uint8_t *data)
{
    assert(difficulty == 256);
    memcpy(data, (uint8_t[]){0, 0x14, 0, 0, 0, 0xFF}, 6);
}

void pll_get_parameters(float target, uint16_t min, uint16_t max, uint8_t *feedback,
                        uint8_t *reference, uint8_t *divider1, uint8_t *divider2,
                        float *actual)
{
    assert((min == 144 && max == 235) || (min == 160 && max == 239 && target == 327));
    *feedback = 192;
    *reference = 2;
    *divider1 = 4;
    *divider2 = 2;
    *actual = target;
}

void do_frequency_transition(void *context, set_hash_frequency_fn set_frequency)
{
    GlobalState *state = context;
    state->POWER_MANAGEMENT_MODULE.actual_frequency =
        set_frequency(state->POWER_MANAGEMENT_MODULE.frequency_value);
}

void free_bm_job(bm_job *job) { freed_job = job; }
static void vTaskDelay(unsigned ms) { delay_ms += ms; }
static void bitaxe_gamma602_log_read_retry(void *context, const char *message)
{
    (void)context;
    (void)message;
}

/* DRIVER_UNDER_TEST */

static bool wrote_register(uint8_t command, uint8_t reg, uint32_t value)
{
    const uint8_t packet[] = {command, 9, 0, reg, value >> 24, value >> 16, value >> 8, value};
    for (size_t i = 0; i < writes; ++i) {
        if (lengths[i] == 11 && memcmp(requests[i] + 2, packet, sizeof(packet)) == 0) {
            return true;
        }
    }
    return false;
}

static void check_bm1373(void)
{
    bm_job *slots[M45_ASIC_JOB_SLOTS] = {0};
    uint8_t valid[M45_ASIC_JOB_SLOTS] = {0};
    GlobalState state = {
        .DEVICE_CONFIG.family = {.asic_count = 2, .voltage_domains = 2,
                                 .asic = {.model = M45_ASIC_BM1373, .difficulty = 256}},
        .POWER_MANAGEMENT_MODULE.frequency_value = 327,
        .ASIC_TASK_MODULE.active_jobs = slots,
        .valid_jobs = valid,
        .valid_jobs_lock = PTHREAD_MUTEX_INITIALIZER,
    };
    const m45_asic_driver_t *asic = &m45_bm1373_driver;
    writes = fast_baud = flushes = 0;
    chip_present = false;
    assert(asic->init(&state) == 0 && writes == 1 && fast_baud == 0);
    chip_present = true;
    writes = 0;
    failed_reg_writes = 3;
    assert(asic->init(&state) == 0 && fast_baud == 3000000 && flushes == 1);
    assert(asic->receive_result(&state) == NULL);
    writes = delay_ms = 0;
    assert(asic->init(&state) == 2 && flushes == 2 && state.POWER_MANAGEMENT_MODULE.actual_frequency == 327);
    assert(requests[0][2] == 0x52 && requests[1][2] == 0x53);
    assert(requests[2][2] == 0x40 && requests[2][4] == 0);
    assert(requests[3][2] == 0x40 && requests[3][4] == 0x10);
    const uint8_t domain_end_write[] = {0x41, 0x09, 0x10, 0x58, 0x00, 0x01, 0xF1, 0x11};
    assert(memcmp(requests[8] + 2, domain_end_write, sizeof(domain_end_write)) == 0);
    assert(wrote_register(0x51, 0xA8, 0xF00701F0));
    assert(wrote_register(0x51, 0x3C, 0x8000805A));
    assert(wrote_register(0x51, 0x10, 0x00001EB5));
    assert(asic->set_max_baud() == 3000000);
    writes = 0;
    asic->poll_registers(2);
    assert(writes == 6 && requests[5][2] == 0x52 && requests[5][5] == 0x8C);
    memcpy(response, (const uint8_t[]){0xAA,0x55,0,0,0,5,0x10,0x88,0,0,0}, 11);
    const task_result *reply = asic->receive_result(&state);
    assert(reply && reply->asic_nr == 1 && reply->register_type == REGISTER_DOMAIN_0_COUNT);
    bm_job job = {.starting_nonce = 1};
    job_id = 0;
    asic->send_work(&state, &job);
    assert(valid[24] && requests[writes - 1][4] == 24 && requests[writes - 1][5] == 1);
    memcpy(response, (const uint8_t[]){0xAA,0x55,1,0x30,0,0,0,0x36,0xAB,0xCD,0x80}, 11);
    reply = asic->receive_result(&state);
    assert(reply && reply->asic_nr == 1 && reply->job_id == 24 && reply->version_bits == (0xABCDu << 13));
    pthread_mutex_destroy(&state.valid_jobs_lock);
}

static void check_variant(m45_asic_model_t model, uint16_t chip_id, float frequency, uint8_t chips)
{
    const bool ultra = model == M45_ASIC_BM1366;
    bm_job *slots[M45_ASIC_JOB_SLOTS] = {0};
    uint8_t valid[M45_ASIC_JOB_SLOTS] = {0};
    GlobalState state = {
        .DEVICE_CONFIG.family.asic.model = model,
        .DEVICE_CONFIG.family.asic.difficulty = 256,
        .DEVICE_CONFIG.family.asic.core_count = ultra ? 112 : 80,
        .DEVICE_CONFIG.family.asic_count = chips,
        .POWER_MANAGEMENT_MODULE.frequency_value = frequency,
        .ASIC_TASK_MODULE.active_jobs = slots,
        .valid_jobs = valid,
        .valid_jobs_lock = PTHREAD_MUTEX_INITIALIZER,
    };
    const m45_asic_driver_t *asic = &m45_bm136x_driver;
    expected_chip_id = chip_id;
    expected_chips = chips;
    chip_present = false;
    writes = delay_ms = 0;
    assert(asic->init(&state) == 0);
    assert(asic->receive_result(&state) == NULL);
    assert(writes == (ultra ? 4 : 5));

    chip_present = true;
    writes = delay_ms = 0;
    assert(asic->init(&state) == chips);
    assert(writes < 64 && delay_ms == (ultra ? 0u : 500u * chips));
    assert(wrote_register(0x51, 0x3C, ultra ? 0x80008020 : 0x80008018));
    assert(wrote_register(0x41, 0x2C, 0x007C0003) == ultra);
    assert(wrote_register(0x51, 0x08, 0x50C00231));
    assert(wrote_register(0x51, 0x10,
                          (uint32_t)(4294967296.0 / 128 / _next_power_of_two(chips) * 25 / frequency / 2)));
    assert(asic->set_max_baud() == 1000000);
    assert(wrote_register(0x51, 0x28, 0x11300200));
    for (size_t i = 0; i < writes; ++i) {
        assert(requests[i][lengths[i] - 1] == crc5(requests[i] + 2, lengths[i] - 3));
    }

    writes = 0;
    asic->poll_registers(chips);
    const uint8_t last_address = (chips - 1) * (256 / chips);
    assert(writes == 6u * chips && requests[0][2] == 0x42 && requests[5][5] == 0x8C);
    assert(requests[writes - 1][4] == last_address && requests[writes - 1][5] == 0x8C);
    memcpy(response, (uint8_t[]){0xAA, 0x55, 0, 0, 0x12, 0x34, last_address, 0x89, 0, 0, 0}, 11);
    const task_result *register_reply = asic->receive_result(&state);
    assert(register_reply && register_reply->register_type == REGISTER_DOMAIN_1_COUNT);
    assert(register_reply->value == 0x1234 && register_reply->timestamp_us == 100);
    assert(register_reply->asic_nr == chips - 1);

    bm_job work = {.starting_nonce = 0x01020304, .version = 0x11223344};
    work.merkle_root[0] = 0xAB;
    work.prev_block_hash[0] = 0xCD;
    bool observed[M45_ASIC_JOB_SLOTS] = {0};
    job_id = 0;
    freed_job = NULL;
    for (unsigned i = 0; i < M45_ASIC_MIN_JOB_ID_ROTATION + 1; ++i) {
        asic->send_work(&state, &work);
        const uint8_t *frame = requests[writes - 1];
        const uint8_t id = frame[4];
        assert(frame[2] == 0x21 && frame[5] == 1 && lengths[writes - 1] == 88);
        assert(id == ((i + 1) * (ultra ? 8 : 24)) % M45_ASIC_JOB_SLOTS);
        assert(valid[id] && slots[id] == &work);
        assert(observed[id] == (i == M45_ASIC_MIN_JOB_ID_ROTATION));
        observed[id] = true;
        assert(frame[6] == 4 && frame[18] == 0xAB && frame[50] == 0xCD && frame[82] == 0x44);
        assert(crc16_false(frame + 2, 84) == ((unsigned)frame[86] << 8 | frame[87]));

        const uint8_t result_id = ultra ? id | 7 : (id << 1) | 13;
        memcpy(response, (uint8_t[]){0xAA, 0x55, 0x12, 0x34, 0x56, 0x78, 0, result_id,
                                    0xAB, 0xCD, 0x80}, 11);
        const task_result *nonce_reply = asic->receive_result(&state);
        assert(nonce_reply && nonce_reply->register_type == REGISTER_INVALID);
        assert(nonce_reply->job_id == id && nonce_reply->nonce == 0x78563412);
        assert(nonce_reply->small_core_id == (ultra ? 7 : 13));
        assert(nonce_reply->version_bits == (0xABCDu << 13) && nonce_reply->asic_nr == 0);
    }
    assert(freed_job == &work);
    pthread_mutex_destroy(&state.valid_jobs_lock);
}

int main(void)
{
    check_variant(M45_ASIC_BM1366, 0x1366, 485.0f, 1);
    check_variant(M45_ASIC_BM1368, 0x1368, 490.0f, 1);
    check_variant(M45_ASIC_BM1366, 0x1366, 485.0f, 6);
    check_variant(M45_ASIC_BM1368, 0x1368, 490.0f, 6);
    check_bm1373();
    puts("BM1366, BM1368, and BM1373 discovery, setup, polling, and nonce decoding passed.");
}
