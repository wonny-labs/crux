/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The HAL's own trng_ReadEntropy() and TRNG_GetRandomData(), copied by test_driver.py from the
 * workspace's hal_nxp into hal_functions.inc, with their register macros mapped to the model.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "fsl_trng.h"

#define TRNG_ENT_COUNT 16u
#define TRNG_RD_MCTL_ENT_VAL(base) ((void)(base), model_mctl_ent_val())
#define TRNG_RD_MCTL_ERR(base) ((void)(base), model_mctl_err())
#define TRNG_WR_MCTL_ERR(base, value) ((void)(base), model_mctl_write_err(value))
#define TRNG_RD_ENT(base, index) ((void)(base), model_ent_read(index))

#include "hal_functions.inc"
