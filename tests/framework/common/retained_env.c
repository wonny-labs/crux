/* SPDX-License-Identifier: Apache-2.0 */

/*
 * Test-only retained memory for the native_sim scenarios (dts/bindings/vnd,retained-env.yaml).
 * Zephyr has no retained memory on native_sim that survives the restart of
 * CONFIG_NATIVE_SIM_REBOOT, which runs the program again with execv(). The environment of the
 * process survives that call, so this driver puts its bytes into an environment variable for each
 * node when the program ends, as hexadecimal text, and reads them back at the next start. It is a
 * project-specific workaround for the scenarios and models no board: whether a board's retained
 * RAM survives its resets is a board fact (specification section 5.6).
 */

#define DT_DRV_COMPAT vnd_retained_env

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <nsi_host_trampolines.h>
#include <posix_native_task.h>
#include <zephyr/device.h>
#include <zephyr/drivers/retained_mem.h>
#include <zephyr/kernel.h>

typedef struct {
    const char *name; /* Of the environment variable. */
    uint8_t *area;
    size_t size;
    char *text; /* 2 * size + 1 bytes. */
} env_config_t;

static int nibble(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    return -1;
}

static void persist(const env_config_t *config)
{
    static const char digits[] = "0123456789abcdef";

    for (size_t index = 0; index < config->size; index++) {
        config->text[2 * index] = digits[config->area[index] >> 4];
        config->text[2 * index + 1] = digits[config->area[index] & 0x0f];
    }
    config->text[2 * config->size] = '\0';
    (void)nsi_host_setenv(config->name, config->text, 1);
}

static int env_init(const struct device *dev)
{
    const env_config_t *config = dev->config;
    const char *stored = nsi_host_getenv(config->name);

    /* A first start has no variable: the area holds zeros, which no retention prefix matches. */
    memset(config->area, 0, config->size);
    if (stored == NULL || strlen(stored) != 2 * config->size) {
        return 0;
    }
    for (size_t index = 0; index < config->size; index++) {
        const int high = nibble(stored[2 * index]);
        const int low = nibble(stored[2 * index + 1]);

        if (high < 0 || low < 0) {
            memset(config->area, 0, config->size);
            return 0;
        }
        config->area[index] = (uint8_t)((high << 4) | low);
    }
    return 0;
}

static ssize_t env_size(const struct device *dev)
{
    const env_config_t *config = dev->config;

    return (ssize_t)config->size;
}

static int env_read(const struct device *dev, off_t offset, uint8_t *buffer, size_t size)
{
    const env_config_t *config = dev->config;

    memcpy(buffer, &config->area[offset], size);
    return 0;
}

static int env_write(const struct device *dev, off_t offset, const uint8_t *buffer, size_t size)
{
    const env_config_t *config = dev->config;

    memcpy(&config->area[offset], buffer, size);
    return 0;
}

static int env_clear(const struct device *dev)
{
    const env_config_t *config = dev->config;

    memset(config->area, 0, config->size);
    return 0;
}

static DEVICE_API(retained_mem, env_api) = {
    .size = env_size,
    .read = env_read,
    .write = env_write,
    .clear = env_clear,
};

#define ENV_DEVICE(inst)                                                                           \
    static uint8_t env_area_##inst[DT_INST_PROP(inst, size)];                                      \
    static char env_text_##inst[2 * DT_INST_PROP(inst, size) + 1];                                 \
    static const env_config_t env_config_##inst = {                                                \
        "CRUX_FRAMEWORK_TEST_RETAINED_" #inst,                                                     \
        env_area_##inst,                                                                           \
        sizeof env_area_##inst,                                                                    \
        env_text_##inst,                                                                           \
    };                                                                                             \
    DEVICE_DT_INST_DEFINE(inst, env_init, NULL, NULL, &env_config_##inst, PRE_KERNEL_1,            \
                          CONFIG_RETAINED_MEM_INIT_PRIORITY, &env_api);
DT_INST_FOREACH_STATUS_OKAY(ENV_DEVICE)

/* A restart runs the ON_EXIT tasks first (boards/native/native_sim/reboot_bottom.c). */
#define PERSIST(inst) persist(&env_config_##inst);
static void persist_all(void){DT_INST_FOREACH_STATUS_OKAY(PERSIST)} NATIVE_TASK(persist_all,
                                                                                ON_EXIT, 1);
