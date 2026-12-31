/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Control interface of the test-only eMMC simulator. It is a model written from the needs of the
 * Zephyr MMC stack, so results show how the stack behaves against it and not how a device behaves.
 */
#ifndef CRUX_TESTS_EMMC_SIM_H
#define CRUX_TESTS_EMMC_SIM_H

#include <stdbool.h>
#include <stdint.h>

enum emmc_sim_op { EMMC_SIM_OP_READ, EMMC_SIM_OP_WRITE, EMMC_SIM_OP_FLUSH };

/* Fail the nth operation (1-based) for `attempts` consecutive tries; UINT32_MAX is a hard fault. */
void emmc_sim_fail(enum emmc_sim_op op, uint32_t nth, uint32_t attempts);
void emmc_sim_fail_command(uint8_t opcode, uint32_t nth, uint32_t attempts);

/* Fails the reads or writes that touch a range of sectors, such as one field of an image trailer.
 * Unlike the two calls above, a test need not know how many commands come before the access. */
struct emmc_sim_range_fault {
    enum emmc_sim_op op; /* EMMC_SIM_OP_READ or EMMC_SIM_OP_WRITE */
    uint32_t sector;     /* first sector of the range */
    uint32_t sectors;    /* a command that shares one sector with the range matches */
    uint32_t skip;       /* matching commands that still succeed first */
    uint32_t count;      /* matching commands that then fail, UINT32_MAX for a lasting fault */
    /* For a write: the data is stored and the command is then reported as failed. With a cache the
     * data is held there, so a read sees it and a power cut before the next flush loses it. */
    bool stored;
};

/* Arms one range fault, in place of any other. A command that it fails fails whatever its retries.
 * It ends with its count or with emmc_sim_clear_faults(). Returns -EINVAL, and leaves none armed,
 * for a fault that could never fail a command: an empty range or one that leaves the device, a
 * count of 0, a flush, or `stored` for a read.
 *
 * Two limits. The simulator does not know who sent a command, so the fault meets every user of the
 * sectors, for example a test that reads the disk itself. And emmc_sim_stats counts a failed
 * command as every other, as emmc_sim_fail() does. */
int emmc_sim_fail_range(const struct emmc_sim_range_fault *fault);
/* Commands that the range fault failed since it was armed, 0 after emmc_sim_clear_faults(). */
uint32_t emmc_sim_range_failures(void);

void emmc_sim_reject_next_switch(void);         /* next CMD6 sets status bit 7 */
void emmc_sim_status_not_ready(uint32_t count); /* next `count` CMD13 report not ready */
void emmc_sim_hold_busy(bool busy);             /* sdhc_card_busy reports busy now */
/* Armed now, taking effect only after the next CMD6, so that a wait before the flush does not use
 * them up. Bit 7 from a rejected switch appears in the first CMD13 after that CMD6.
 * Without `forever`, the card is busy for one sdhc_card_busy poll, which is also the busy period
 * of any CMD6 or write. */
void emmc_sim_busy_after_switch(bool forever);
void emmc_sim_not_ready_after_switch(uint32_t count);
void emmc_sim_clear_faults(void);
/* A power cut for a test that goes on in the same process. The nth write or flush command from now
 * (1-based, both kinds counted together) and every later command of any kind do not run and fail,
 * until the power is on again. Then what the cache held is lost, and faults are cleared. The cut is
 * between two commands: none runs in part. The card stays initialised, unlike after a real cut, so
 * a test of the initialisation restarts the process instead (tests/native/emmc_restart). */
void emmc_sim_cut_power_at(uint32_t nth);
bool emmc_sim_power_is_off(void);
void emmc_sim_power_on(void);
void emmc_sim_set_cache_kb(uint32_t kb); /* takes effect at the next card init */

/* Sets one byte of the EXT_CSD register. The next card init gives the register its start values
 * again, except BOOT_WP_STATUS (byte 174), which stands for what a bootloader left there. */
void emmc_sim_set_ext_csd(uint32_t index, uint8_t value);
/* The next read of the EXT_CSD register reports success and transfers nothing. */
void emmc_sim_drop_next_ext_csd(void);

/* Each counter is requests received, one per sdhc_request whatever its outcome. */
struct emmc_sim_stats {
    uint32_t requests; /* every command, those without a counter of their own as well */
    uint32_t ext_csd_reads;
    uint32_t reads, writes, flush_commands, status_reads;
    uint32_t misaligned_transfers; /* data buffers not aligned to CONFIG_SDHC_BUFFER_ALIGNMENT */
    bool cache_on;
};

void emmc_sim_get_stats(struct emmc_sim_stats *out);
void emmc_sim_reset_stats(void);

/* What would survive a power cut, which leaves out data still held in the cache. */
int emmc_sim_read_persistent(uint32_t sector, void *out, uint32_t count);

/* Put bytes on the medium behind the host's back, as if they had been there at power-on. */
int emmc_sim_write_persistent(uint32_t sector, const void *in, uint32_t count);

/* Adds a mark to the trace given with --emmc-trace. */
void emmc_sim_trace_mark(uint32_t id);

#endif /* CRUX_TESTS_EMMC_SIM_H */
