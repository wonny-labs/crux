/* SPDX-License-Identifier: Apache-2.0 */
#ifndef FLOOD_ETHERNET_H
#define FLOOD_ETHERNET_H

/*
 * An Ethernet driver for the flood test, with the receive pattern of Zephyr's driver for the RT1060
 * (drivers/ethernet/eth_nxp_enet.c, v4.5.0): a ring of six frames, an interrupt that masks itself,
 * and a cooperative thread of priority 2 that reads until the ring is empty, or pauses while no
 * packet buffer is free. It differs in that it counts its frames, which that driver does not.
 *
 * native_sim runs code in no simulated time. The driver therefore spends a chosen time on each
 * frame, which is an input of the test and not a measurement of any board.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/net/net_if.h>

#define FLOOD_FRAME_BYTES 60u /* the smallest Ethernet frame without its checksum */

typedef struct {
    uint32_t frames_per_s;
    uint32_t cost_us; /* the processor time of the driver for each frame */
    uint32_t duration_ms;
} flood_load_t;

/* Receive copies of the frame at this rate for this time. The end needs no thread, because a flood
 * can keep every thread of the test from running. A second start replaces the first. */
void flood_ethernet_start(const uint8_t frame[FLOOD_FRAME_BYTES], flood_load_t load);

/* Receive one frame, beside a running flood. False while an earlier one waits. */
bool flood_ethernet_receive(const uint8_t *frame, size_t length);

/* Frames that found the ring full since the start. The controller drops them, and no counter of
 * the driver shows them. */
uint32_t flood_ethernet_overruns(void);

/* Frames on which the driver spent its time since the start, also those that found no packet
 * buffer. */
uint32_t flood_ethernet_frames_read(void);

/* Two more Ethernet interfaces, which carry no frame: one without IPv4, as Zephyr leaves the
 * conduit of a switch (subsys/net/l2/ethernet/dsa/dsa_core.c), and one more than the image has IPv4
 * for. */
struct net_if *flood_ethernet_conduit(void);
struct net_if *flood_ethernet_spare(void);

/* The test's: called for each frame that the device sends, on the sending thread. */
void flood_ethernet_sent(const uint8_t *frame, size_t length);

#endif
