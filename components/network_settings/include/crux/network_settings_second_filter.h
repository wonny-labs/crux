/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file
 * @brief Keep a service off the second network interface.
 *
 * Status: Experimental (ADR-0001 decision 4). For an image with
 * CONFIG_CRUX_NETWORK_SETTINGS_SECOND_FILTER; the Zephyr composition implements it.
 */
#ifndef CRUX_NETWORK_SETTINGS_SECOND_FILTER_H
#define CRUX_NETWORK_SETTINGS_SECOND_FILTER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Drop, from now on, every IPv4 TCP packet that comes in on the second interface for one of these
 * ports, whatever address of the device it names.
 *
 * A listener's address alone does not do this: one that listens on every address answers on both
 * interfaces, and Zephyr also accepts a packet for the address of the other interface. A VLAN on
 * the same port is an interface of its own, and its packets are not dropped.
 *
 * @param ports Port numbers in host order. Not copied: the array must stay valid and unchanged.
 * @param count How many.
 *
 * Call it once, on one thread, before the interface gets an address; a later call does nothing. It
 * is a rule at the head of Zephyr's list for packets to this device. A rule that the application
 * adds goes in with npf_insert_local_in_recv_rule(), because Zephyr appends nothing behind the
 * default rule that this call puts in an empty list. When the chosen node has no network interface,
 * it logs an error and drops nothing.
 */
void crux_network_second_refuse_tcp(const uint16_t *ports, size_t count);

#ifdef __cplusplus
}
#endif

#endif
