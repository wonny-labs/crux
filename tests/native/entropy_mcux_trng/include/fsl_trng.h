/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Host stand-in for the MCUXpresso TRNG header. TRNG_GetRandomData() is the HAL's own function
 * body, which test_driver.py copies from the workspace's hal_nxp; model.c models TRNG_Init() and
 * the registers.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

typedef int32_t status_t;

enum {
    kStatus_Success = 0,
    kStatus_Fail = 1,
    kStatus_InvalidArgument = 4,
};

typedef struct trng_registers TRNG_Type;

typedef struct {
    uint32_t unused;
} trng_config_t;

status_t TRNG_GetDefaultConfig(trng_config_t *userConfig);
status_t TRNG_Init(TRNG_Type *base, const trng_config_t *userConfig);
status_t TRNG_GetRandomData(TRNG_Type *base, void *data, size_t dataSize);

/* The register model in model.c. Each call is one register access and a point where a thread can be
 * preempted. */
uint32_t model_mctl_ent_val(void);
uint32_t model_mctl_err(void);
void model_mctl_write_err(uint32_t value);
uint32_t model_ent_read(uint32_t index);
