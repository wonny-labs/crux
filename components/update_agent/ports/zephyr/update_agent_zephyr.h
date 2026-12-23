/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Private to the Zephyr providers of the update agent and to Crux's tests: the key port that the
 * product implements, and a test control. A product includes <crux/update_agent_key_port.h>
 * instead.
 *
 * Partitions, by node label: slot0_partition and slot1_partition (MCUboot's image 0 slots), and
 * crux_update_record_partition, the dedicated attempt record partition of row W3: at least two
 * erase sectors for NVS (CONFIG_CRUX_UPDATE_AGENT_RECORD_NVS), or at least four erase pages of
 * one size for the record slots (CONFIG_CRUX_UPDATE_AGENT_RECORD_FLASH).
 */
#ifndef CRUX_UPDATE_AGENT_ZEPHYR_H
#define CRUX_UPDATE_AGENT_ZEPHYR_H

#include <crux/update_agent_key_port.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Test control: forgets the record provider's mounted state and sequence number, as a reset does.
 * Called by a test composition between two simulated boots. A product never calls it.
 */
void crux_update_zephyr_record_reset(void);

#ifdef __cplusplus
}
#endif

#endif /* CRUX_UPDATE_AGENT_ZEPHYR_H */
