#pragma once

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>

#include "esp_transport.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "freertos/semphr.h"
#include "m45_asic_driver.h"
#include "m45_board_profile.h"
#include "mining.h"
#include "m45_config.h"
#include "m45_fault_log.h"

typedef struct {
    float fan_perc;
    uint16_t fan_rpm;
    uint16_t fan_primary_rpm;
    uint16_t fan_secondary_rpm;
    float chip_temp_avg;
    float vr_temp;
    float voltage;
    float frequency_value;
    float actual_frequency;
    float power;
    float current;
    float core_voltage;
} PowerManagementModule;

typedef struct {
    uint64_t shares_accepted;
    uint64_t shares_rejected;
    uint64_t work_received;
    uint64_t best_session_nonce_diff;
    char pool_url[M45_POOL_HOST_MAX + 1];
    uint16_t pool_port;
    char pool_user[M45_POOL_USER_MAX + 1];
    char pool_pass[M45_POOL_PASS_MAX + 1];
    uint16_t power_fault;
    bool hardware_fault;
    char hardware_fault_msg[M45_FAULT_MESSAGE_MAX + 1];
} SystemModule;

typedef struct {
    bm_job **active_jobs;
    bm_job *current_job;
    SemaphoreHandle_t semaphore;
} AsicTaskModule;

typedef struct {
    DeviceConfig DEVICE_CONFIG;
    const m45_asic_driver_t *asic_driver;
    PowerManagementModule POWER_MANAGEMENT_MODULE;
    SystemModule SYSTEM_MODULE;
    AsicTaskModule ASIC_TASK_MODULE;

    char *extranonce_str;
    int extranonce_2_len;

    uint8_t *valid_jobs;
    pthread_mutex_t valid_jobs_lock;

    double pool_difficulty;
    uint32_t version_mask;

    esp_transport_handle_t transport;
    portMUX_TYPE stratum_mux;
    int send_uid;

    bool ASIC_initalized;
} GlobalState;
