/* SPDX-License-Identifier: Apache-2.0 */
#ifndef RESET_PORT_H
#define RESET_PORT_H

/*
 * What the reset record (reset_record.h) and the reset input (reset_input.h) need of the system:
 * the two copies of the record on their partition, and time. The adapter zone implements it
 * (framework/ports/zephyr/reset_zephyr.c); the host tests give their own.
 *
 * All calls come from one thread at a time: the thread of the start function, then the framework's
 * reboot thread, which the start function starts after its last call.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Read the first bytes of a copy, 0 or 1. False when the partition does not answer. */
bool crux_framework_reset_port_read(unsigned copy, uint8_t *data, size_t size);

/* Replace a copy. False when the erase or the write failed; the copy can then hold anything, and
 * the other copy is as it was. */
bool crux_framework_reset_port_write(unsigned copy, const uint8_t *data, size_t size);

/* Milliseconds since the start of the device, which wrap. */
uint32_t crux_framework_reset_port_uptime(void);

void crux_framework_reset_port_msleep(uint32_t ms);

#endif
