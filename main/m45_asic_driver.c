#include "m45_asic_driver.h"
#include "bm1370.h"

static const m45_asic_driver_t bm1370_driver = {
    .init = BM1370_init,
    .set_max_baud = BM1370_set_max_baud,
    .set_frequency = BM1370_send_hash_frequency,
    .set_nonce_space = BM1370_set_nonce_space,
    .set_version_mask = BM1370_set_version_mask,
    .set_difficulty = BM1370_set_job_difficulty,
    .send_work = BM1370_send_work,
    .receive_result = BM1370_process_work,
    .poll_registers = BM1370_read_registers,
    .chain_failure = "no BM1370 detected",
    .nonce_space_fraction = BM1370_NONCE_SPACE_PERCENT,
};

const m45_asic_driver_t *m45_asic_driver_for(m45_asic_model_t model)
{
    switch (model) {
    case M45_ASIC_BM1397:
        return &m45_bm1397_driver;
    case M45_ASIC_BM1366:
    case M45_ASIC_BM1368:
        return &m45_bm136x_driver;
    case M45_ASIC_BM1370:
        return &bm1370_driver;
    case M45_ASIC_BM1373:
        return &m45_bm1373_driver;
    default:
        return NULL;
    }
}
