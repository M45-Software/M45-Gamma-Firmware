#pragma once

#include "asic_frequency_transition.h"
#include "bitmain_asic.h"
#include "m45_board_profile.h"
#include "mining.h"

#define M45_ASIC_JOB_SLOTS 128
#define M45_ASIC_MIN_JOB_ID_ROTATION 16

typedef struct {
    uint8_t (*init)(void *state);
    int (*set_max_baud)(void);
    set_hash_frequency_fn set_frequency;
    void (*set_nonce_space)(double fraction, float frequency, uint16_t chips, uint16_t cores);
    void (*set_version_mask)(uint32_t mask);
    void (*set_difficulty)(double difficulty);
    void (*send_work)(void *state, bm_job *job);
    task_result *(*receive_result)(void *state);
    void (*poll_registers)(uint8_t chips);
    const char *chain_failure;
    double nonce_space_fraction;
    bool use_profile_job_interval;
    bool uses_software_midstates;
} m45_asic_driver_t;

const m45_asic_driver_t *m45_asic_driver_for(m45_asic_model_t model);

extern const m45_asic_driver_t m45_bm136x_driver;
extern const m45_asic_driver_t m45_bm1373_driver;
extern const m45_asic_driver_t m45_bm1397_driver;
