/* BM1366/BM1368 register sequences and wire formats from bitaxeorg/ESP-Miner
 * v2.15.4, components/asic/bm1366.c and bm1368.c (GPL-3.0).
 */
#include "m45_asic_driver.h"

#include <math.h>
#include <string.h>

#include "asic_crc.h"
#include "asic_pll.h"
#include "asic_serial.h"
#include "bitaxe_hw.h"
#include "esp_log.h"
#include "freertos/task.h"
#include "global_state.h"
#include "utils.h"

#define TYPE_JOB 0x20
#define TYPE_COMMAND 0x40
#define GROUP_ALL 0x10
#define CMD_ADDRESS 0x00
#define CMD_WRITE 0x01
#define CMD_READ 0x02
#define CMD_INACTIVE 0x03
#define RESPONSE_LENGTH 11
#define RESPONSE_IS_JOB 0x80
#define NONCE_SPACE_FRACTION 1.0
#define JOB_PAYLOAD_LENGTH 82

typedef struct {
    uint8_t address;
    register_type_t type;
} monitored_register_t;

static const monitored_register_t monitored_registers[] = {
    {0x4C, REGISTER_ERROR_COUNT},
    {0x88, REGISTER_DOMAIN_0_COUNT},
    {0x89, REGISTER_DOMAIN_1_COUNT},
    {0x8A, REGISTER_DOMAIN_2_COUNT},
    {0x8B, REGISTER_DOMAIN_3_COUNT},
    {0x8C, REGISTER_TOTAL_COUNT},
};

static const char *TAG = "bm136x";
static task_result result;
static unsigned address_interval;
static uint8_t job_id;

static void send_frame(uint8_t command, const uint8_t *payload, size_t size)
{
    uint8_t frame[JOB_PAYLOAD_LENGTH + 6];
    const bool job = (command & TYPE_JOB) != 0;
    frame[0] = 0x55;
    frame[1] = 0xAA;
    frame[2] = command;
    frame[3] = size + (job ? 4 : 3);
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

static void write_register(uint8_t group, uint8_t chip, uint8_t reg, uint32_t value)
{
    const uint8_t payload[] = {chip, reg, value >> 24, value >> 16, value >> 8, value};
    send_frame(TYPE_COMMAND | group | CMD_WRITE, payload, sizeof(payload));
}

static void set_version_mask(uint32_t mask)
{
    write_register(GROUP_ALL, 0, 0xA4, 0x90000000u | ((mask >> 13) & UINT16_MAX));
}

static void set_difficulty(double difficulty)
{
    uint8_t payload[6];
    get_difficulty_mask(difficulty, payload);
    send_frame(TYPE_COMMAND | GROUP_ALL | CMD_WRITE, payload, sizeof(payload));
}

static void set_nonce_space(double fraction, float frequency, uint16_t chips, uint16_t cores)
{
    if (!(frequency > 0.0f) || !isfinite(frequency) || chips == 0 || cores == 0) {
        return;
    }
    const double hashes = NONCE_SPACE / _next_power_of_two(cores) / _next_power_of_two(chips);
    const double counter = fraction * hashes * FREQ_MULT / frequency * 0.5;
    if (counter >= 0.0 && counter <= UINT32_MAX) {
        write_register(GROUP_ALL, 0, 0x10, (uint32_t)counter);
    }
}

static float set_frequency(float target)
{
    uint8_t feedback, reference, divider1, divider2;
    float actual;
    pll_get_parameters(target, 144, 235, &feedback, &reference, &divider1, &divider2, &actual);
    if (reference == 0 || divider1 == 0 || divider2 == 0) {
        return 0.0f;
    }
    const uint8_t scale = FREQ_MULT * feedback / reference >= 2400.0f ? 0x50 : 0x40;
    const uint8_t dividers = ((divider1 - 1) << 4) | (divider2 - 1);
    write_register(GROUP_ALL, 0, 0x08,
                   ((uint32_t)scale << 24) | ((uint32_t)feedback << 16) |
                   ((uint32_t)reference << 8) | dividers);
    return actual;
}

static void request_chip_id(void *state)
{
    (void)state;
    send_frame(TYPE_COMMAND | GROUP_ALL | CMD_READ, (const uint8_t[]){0, 0}, 2);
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
    const bool bm1366 = family->asic.model == M45_ASIC_BM1366;
    const uint16_t chip_id = bm1366 ? 0x1366 : 0x1368;
    const uint32_t core_control = bm1366 ? 0x80008540 : 0x80008B00;
    const uint32_t clock_delay = bm1366 ? 0x80008020 : 0x80008018;
    address_interval = 0;

    for (unsigned i = 0; i < (bm1366 ? 3u : 4u); ++i) {
        set_version_mask(STRATUM_DEFAULT_VERSION_MASK);
    }
    const int chips = count_asic_chips(family->asic_count, chip_id, RESPONSE_LENGTH,
                                      request_chip_id, log_chip_id_retry, state);
    if (chips <= 0 || chips != family->asic_count) {
        return 0;
    }

    if (bm1366) {
        write_register(GROUP_ALL, 0, 0xA8, 0x00070000);
        write_register(GROUP_ALL, 0, 0x18, 0xFF0FC100);
    }
    send_frame(TYPE_COMMAND | GROUP_ALL | CMD_INACTIVE, (const uint8_t[]){0, 0}, 2);
    if (!bm1366) {
        write_register(GROUP_ALL, 0, 0xA8, 0x00070000);
        write_register(GROUP_ALL, 0, 0x18, 0xFF0FC100);
        write_register(GROUP_ALL, 0, 0x3C, core_control);
        write_register(GROUP_ALL, 0, 0x3C, clock_delay);
        write_register(GROUP_ALL, 0, 0x14, 0x000000FF);
        write_register(GROUP_ALL, 0, 0x54, 0x00000003);
        write_register(GROUP_ALL, 0, 0x58, 0x02111111);
    }
    address_interval = 256u / (unsigned)chips;
    for (unsigned chip = 0; chip < (unsigned)chips; ++chip) {
        send_frame(TYPE_COMMAND | CMD_ADDRESS,
                   (const uint8_t[]){chip * address_interval, 0}, 2);
    }
    if (bm1366) {
        write_register(GROUP_ALL, 0, 0x3C, core_control);
        write_register(GROUP_ALL, 0, 0x3C, clock_delay);
        set_difficulty(family->asic.difficulty);
        write_register(GROUP_ALL, 0, 0x54, 0x00000003);
        write_register(GROUP_ALL, 0, 0x58, 0x02111111);
        write_register(0, 0, 0x2C, 0x007C0003);
    }
    for (unsigned chip = 0; chip < (unsigned)chips; ++chip) {
        const uint8_t address = chip * address_interval;
        write_register(0, address, 0xA8, 0x000701F0);
        write_register(0, address, 0x18, 0xF000C100);
        write_register(0, address, 0x3C, core_control);
        write_register(0, address, 0x3C, clock_delay);
        write_register(0, address, 0x3C, 0x800082AA);
        if (!bm1366) {
            vTaskDelay(pdMS_TO_TICKS(500));
        }
    }
    if (!bm1366) {
        set_difficulty(family->asic.difficulty);
    }

    do_frequency_transition(state, set_frequency);
    set_nonce_space(NONCE_SPACE_FRACTION, state->POWER_MANAGEMENT_MODULE.actual_frequency,
                    family->asic_count, family->asic.core_count);
    set_version_mask(STRATUM_DEFAULT_VERSION_MASK);
    return chips;
}

static int set_max_baud(void)
{
    write_register(GROUP_ALL, 0, 0x28, 0x11300200);
    return 1000000;
}

static void send_work(void *context, bm_job *job)
{
    GlobalState *state = context;
    const bool bm1366 = state->DEVICE_CONFIG.family.asic.model == M45_ASIC_BM1366;
    job_id = (job_id + (bm1366 ? 8 : 24)) % M45_ASIC_JOB_SLOTS;
    uint8_t payload[JOB_PAYLOAD_LENGTH] = {job_id, 1};
    memcpy(payload + 2, &job->starting_nonce, 4);
    memcpy(payload + 6, &job->target, 4);
    memcpy(payload + 10, &job->ntime, 4);
    memcpy(payload + 14, job->merkle_root, 32);
    memcpy(payload + 46, job->prev_block_hash, 32);
    memcpy(payload + 78, &job->version, 4);

    pthread_mutex_lock(&state->valid_jobs_lock);
    if (state->ASIC_TASK_MODULE.active_jobs[job_id] != NULL) {
        free_bm_job(state->ASIC_TASK_MODULE.active_jobs[job_id]);
    }
    state->ASIC_TASK_MODULE.active_jobs[job_id] = job;
    state->valid_jobs[job_id] = 1;
    pthread_mutex_unlock(&state->valid_jobs_lock);
    send_frame(TYPE_JOB | CMD_WRITE, payload, sizeof(payload));
}

static task_result *receive_result(void *context)
{
    const GlobalState *state = context;
    const bool bm1366 = state->DEVICE_CONFIG.family.asic.model == M45_ASIC_BM1366;
    uint8_t frame[RESPONSE_LENGTH];
    memset(&result, 0, sizeof(result));
    if (receive_work(frame, sizeof(frame), &result.timestamp_us) != ESP_OK ||
        address_interval == 0) {
        return NULL;
    }
    const uint32_t value = ((uint32_t)frame[2] << 24) | ((uint32_t)frame[3] << 16) |
                           ((uint32_t)frame[4] << 8) | frame[5];
    if ((frame[10] & RESPONSE_IS_JOB) == 0) {
        for (size_t i = 0; i < sizeof(monitored_registers) / sizeof(monitored_registers[0]); ++i) {
            if (frame[7] == monitored_registers[i].address) {
                result.register_type = monitored_registers[i].type;
                result.asic_nr = frame[6] / address_interval;
                result.value = value;
                return &result;
            }
        }
        return NULL;
    }

    result.job_id = bm1366 ? frame[7] & 0xF8 : (frame[7] & 0xF0) >> 1;
    result.small_core_id = frame[7] & (bm1366 ? 0x07 : 0x0F);
    result.asic_nr = ((value >> 17) & 0xFF) / address_interval;
    result.core_id = (value >> 25) & 0x7F;
    result.version_bits = (((uint32_t)frame[8] << 8) | frame[9]) << 13;
    memcpy(&result.nonce, frame + 2, sizeof(result.nonce));
    return &result;
}

static void poll_registers(uint8_t chips)
{
    if (address_interval == 0) {
        return;
    }
    for (unsigned chip = 0; chip < chips; ++chip) {
        const uint8_t address = chip * address_interval;
        for (size_t i = 0; i < sizeof(monitored_registers) / sizeof(monitored_registers[0]); ++i) {
            send_frame(TYPE_COMMAND | CMD_READ,
                       (const uint8_t[]){address, monitored_registers[i].address}, 2);
            vTaskDelay(pdMS_TO_TICKS(1));
        }
    }
}

const m45_asic_driver_t m45_bm136x_driver = {
    .init = initialize,
    .set_max_baud = set_max_baud,
    .set_frequency = set_frequency,
    .set_nonce_space = set_nonce_space,
    .set_version_mask = set_version_mask,
    .set_difficulty = set_difficulty,
    .send_work = send_work,
    .receive_result = receive_result,
    .poll_registers = poll_registers,
    .chain_failure = "ASIC chain not detected",
    .nonce_space_fraction = NONCE_SPACE_FRACTION,
    .use_profile_job_interval = true,
};
