/* BM1397 register sequence and wire formats from bitaxeorg/ESP-Miner
 * v2.15.4, components/asic/bm1397.c (GPL-3.0).
 */
#include "m45_asic_driver.h"

#include <string.h>

#include "asic_crc.h"
#include "asic_pll.h"
#include "asic_serial.h"
#include "bitaxe_hw.h"
#include "esp_log.h"
#include "freertos/task.h"
#include "global_state.h"

#define CMD_JOB_WRITE 0x21
#define CMD_WRITE_ALL 0x51
#define CMD_READ_ALL 0x52
#define CMD_INACTIVE 0x53
#define CMD_ADDRESS 0x40
#define CMD_READ_SINGLE 0x42
#define RESPONSE_LENGTH 9
#define JOB_PAYLOAD_LENGTH 146
#define DUPLICATE_NONCE_WINDOW_US 100000

static const char *TAG = "bm1397";
static unsigned address_interval;
static uint8_t job_id;
static task_result result;
static uint64_t previous_nonce_us;
static uint32_t previous_nonce;
static uint8_t previous_reply_id;

static void send_frame(uint8_t command, const uint8_t *payload, size_t size)
{
    const bool job = command == CMD_JOB_WRITE;
    uint8_t frame[JOB_PAYLOAD_LENGTH + 6] = {0x55, 0xAA, command, size + (job ? 4 : 3)};
    memcpy(frame + 4, payload, size);
    if (job) {
        const uint16_t crc = crc16_false(frame + 2, size + 2);
        frame[4 + size] = crc >> 8;
        frame[5 + size] = crc;
    } else {
        frame[4 + size] = crc5(frame + 2, size + 2);
    }
    const int length = (int)size + (job ? 6 : 5);
    if (SERIAL_send(frame, length, false) != length) {
        ESP_LOGE(TAG, "Incomplete ASIC UART write");
    }
}

static void write_register(uint8_t reg, uint32_t value)
{
    const uint8_t payload[] = {0, reg, value >> 24, value >> 16, value >> 8, value};
    send_frame(CMD_WRITE_ALL, payload, sizeof(payload));
}

static void set_difficulty(double difficulty)
{
    uint8_t payload[6];
    get_difficulty_mask(difficulty, payload);
    send_frame(CMD_WRITE_ALL, payload, sizeof(payload));
}

static float set_frequency(float target)
{
    uint8_t feedback, reference, divider1, divider2;
    float actual;
    pll_get_parameters(target, 60, 200, &feedback, &reference, &divider1, &divider2, &actual);
    if (reference == 0 || divider1 == 0 || divider2 == 0) {
        return 0.0f;
    }
    const uint32_t pll = 0x40000000u | ((uint32_t)feedback << 16) |
                         ((uint32_t)reference << 8) | ((uint32_t)divider1 << 4) | divider2;
    for (unsigned i = 0; i < 2; ++i) {
        vTaskDelay(pdMS_TO_TICKS(10));
        write_register(0x70, 0x0F0F0F00);
    }
    for (unsigned i = 0; i < 2; ++i) {
        vTaskDelay(pdMS_TO_TICKS(10));
        write_register(0x08, pll);
    }
    vTaskDelay(pdMS_TO_TICKS(10));
    return actual;
}

static void request_chip_id(void *state)
{
    (void)state;
    send_frame(CMD_READ_ALL, (const uint8_t[]){0, 0}, 2);
}

static void log_chip_id_retry(void *state, bool recovered)
{
    bitaxe_gamma602_log_read_retry(state, recovered ? "ASIC chip-ID read recovered"
                                                   : "ASIC chip-ID read retrying");
}

static uint8_t initialize(void *context)
{
    GlobalState *state = context;
    const FamilyConfig *family = &state->DEVICE_CONFIG.family;
    address_interval = 0;
    previous_nonce_us = 0;
    const int chips = count_asic_chips(family->asic_count, 0x1397, RESPONSE_LENGTH,
                                      request_chip_id, log_chip_id_retry, state);
    if (chips <= 0 || chips != family->asic_count) {
        return 0;
    }
    vTaskDelay(pdMS_TO_TICKS(20));
    send_frame(CMD_INACTIVE, (const uint8_t[]){0, 0}, 2);
    address_interval = 256u / (unsigned)chips;
    for (unsigned chip = 0; chip < (unsigned)chips; ++chip) {
        send_frame(CMD_ADDRESS, (const uint8_t[]){chip * address_interval, 0}, 2);
    }
    write_register(0x80, 0);
    write_register(0x84, 0);
    write_register(0x20, 1);
    write_register(0x3C, 0x80008074);
    set_difficulty(family->asic.difficulty);
    write_register(0x68, 0xC0700111);
    write_register(0x28, 0x0600000F);
    write_register(0x18, 0x00007A31);
    do_frequency_transition(state, set_frequency);
    return chips;
}

static int set_max_baud(void)
{
    write_register(0x18, 0x00006031);
    return 3125000;
}

static void send_work(void *context, bm_job *job)
{
    GlobalState *state = context;
    job_id = (job_id + 4) % M45_ASIC_JOB_SLOTS;
    uint8_t payload[JOB_PAYLOAD_LENGTH] = {job_id, job->num_midstates};
    memcpy(payload + 2, &job->starting_nonce, 4);
    memcpy(payload + 6, &job->target, 4);
    memcpy(payload + 10, &job->ntime, 4);
    memcpy(payload + 14, job->merkle_root, 4);
    memcpy(payload + 18, job->midstate, 32);
    if (job->num_midstates == 4) {
        memcpy(payload + 50, job->midstate1, 32);
        memcpy(payload + 82, job->midstate2, 32);
        memcpy(payload + 114, job->midstate3, 32);
    }
    pthread_mutex_lock(&state->valid_jobs_lock);
    if (state->ASIC_TASK_MODULE.active_jobs[job_id] != NULL) {
        free_bm_job(state->ASIC_TASK_MODULE.active_jobs[job_id]);
    }
    state->ASIC_TASK_MODULE.active_jobs[job_id] = job;
    state->valid_jobs[job_id] = 1;
    pthread_mutex_unlock(&state->valid_jobs_lock);
    send_frame(CMD_JOB_WRITE, payload, sizeof(payload));
}

static task_result *receive_result(void *context)
{
    (void)context;
    uint8_t frame[RESPONSE_LENGTH];
    memset(&result, 0, sizeof(result));
    if (receive_work(frame, sizeof(frame), &result.timestamp_us) != ESP_OK ||
        address_interval == 0) {
        return NULL;
    }
    const uint32_t value = ((uint32_t)frame[2] << 24) | ((uint32_t)frame[3] << 16) |
                           ((uint32_t)frame[4] << 8) | frame[5];
    if ((frame[8] & 0x80) == 0) {
        switch (frame[7]) {
        case 0x04: result.register_type = REGISTER_HASHRATE; break;
        case 0x4C: result.register_type = REGISTER_ERROR_COUNT; break;
        default: return NULL;
        }
        result.asic_nr = frame[6] / address_interval;
        result.value = value;
        return &result;
    }
    result.job_id = frame[7] & 0xFC;
    result.midstate_index = frame[7] & 0x03;
    if (result.job_id >= M45_ASIC_JOB_SLOTS) {
        return NULL;
    }
    memcpy(&result.nonce, frame + 2, sizeof(result.nonce));
    if (previous_nonce_us != 0 && result.timestamp_us - previous_nonce_us < DUPLICATE_NONCE_WINDOW_US &&
        previous_nonce == result.nonce && previous_reply_id == frame[7]) {
        return NULL;
    }
    previous_nonce = result.nonce;
    previous_reply_id = frame[7];
    previous_nonce_us = result.timestamp_us;
    result.asic_nr = ((value >> 17) & 0xFF) / address_interval;
    result.core_id = (value >> 25) & 0x7F;
    result.small_core_id = frame[7] & 0x0F;
    return &result;
}

static void poll_registers(uint8_t chips)
{
    for (unsigned chip = 0; chip < chips && address_interval != 0; ++chip) {
        const uint8_t address = chip * address_interval;
        send_frame(CMD_READ_SINGLE, (const uint8_t[]){address, 0x04}, 2);
        vTaskDelay(pdMS_TO_TICKS(1));
        send_frame(CMD_READ_SINGLE, (const uint8_t[]){address, 0x4C}, 2);
        vTaskDelay(pdMS_TO_TICKS(1));
    }
}

const m45_asic_driver_t m45_bm1397_driver = {
    .init = initialize,
    .set_max_baud = set_max_baud,
    .set_frequency = set_frequency,
    .set_difficulty = set_difficulty,
    .send_work = send_work,
    .receive_result = receive_result,
    .poll_registers = poll_registers,
    .chain_failure = "no BM1397 detected",
    .use_profile_job_interval = true,
    .uses_software_midstates = true,
};
