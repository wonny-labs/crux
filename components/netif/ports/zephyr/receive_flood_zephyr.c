/* SPDX-License-Identifier: Apache-2.0 */

/*
 * The flood log of Crux Netif: once a second, Zephyr's system work queue reads the receive counters
 * of each Ethernet interface and writes a line when a flood starts and when it ends
 * (../../src/receive_flood.h). It never runs for a frame, so a flood cannot make it work or write
 * more. A flood that takes the processor from the work queue delays the lines, and the counters
 * still hold it.
 */

#include "../../src/receive_flood.h"

#include <crux/logging.h>

#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/net/ethernet.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/net/net_stats.h>

#define LOG_TAG "network"
#define SAMPLE_PERIOD K_SECONDS(1)
/* Zephyr holds IPv4 on this many interfaces, and Crux serves no other. The conduit of a switch has
 * no IPv4 and takes no place (subsys/net/l2/ethernet/dsa/dsa_core.c). */
#define INTERFACES CONFIG_NET_IF_MAX_IPV4_COUNT

BUILD_ASSERT(CONFIG_CRUX_NETIF_FLOOD_FRAMES_PER_S > 0, "the product states the rate of a flood");

struct watched_interface {
    struct net_if *iface;
    bool refused; /* its driver has no counters, which is said once */
    receive_flood_t flood;
};

/* All of it belongs to the work item. The statistics and the text are too large for the default
 * stack of the system work queue. */
static struct watched_interface watched[INTERFACES];
static struct net_stats_eth statistics;
static char text[160];
static bool left_out; /* an interface found no place, which is said once */

/* A number for the log. The largest value stands for itself and for everything above. */
static uint32_t shown(uint64_t value)
{
    return value > UINT32_MAX ? UINT32_MAX : (uint32_t)value;
}

static void say(crux_log_level_t level)
{
    (void)crux_log_write(level, LOG_TAG, text);
}

static void sample_interface(int index, struct net_if *iface, struct watched_interface *entry)
{
    if (entry->refused) {
        return;
    }
    if (net_mgmt(NET_REQUEST_STATS_GET_ETHERNET, iface, &statistics, sizeof statistics) != 0) {
        entry->refused = true;
        (void)snprintf(text, sizeof text,
                       "receive flood not watched interface=%d: its driver counts no frames",
                       index);
        say(CRUX_LOG_WARN);
        return;
    }
    /* Zephyr's Ethernet layer counts a frame in one of the three, and an unknown protocol is no
     * error there. eth_native_tap.c and eth_nxp_imx_netc.c (v4.5.0) add an error only for a frame
     * that they do not pass on. Other drivers were not checked, and could count a frame twice. */
    const receive_count_t count = {
        .frames = statistics.pkts.rx + statistics.errors.rx + statistics.unknown_protocol,
        .dropped = statistics.errors.rx,
    };
    receive_flood_t *flood = &entry->flood;

    switch (crux_netif_receive_flood_update(flood, (uint64_t)k_uptime_get(), count,
                                            CONFIG_CRUX_NETIF_FLOOD_FRAMES_PER_S)) {
    case RECEIVE_FLOOD_STARTED:
        (void)snprintf(text, sizeof text,
                       "receive flood started interface=%d frames_per_s=%" PRIu32 " limit=%d",
                       index, flood->rate, CONFIG_CRUX_NETIF_FLOOD_FRAMES_PER_S);
        say(CRUX_LOG_WARN);
        break;
    case RECEIVE_FLOOD_ENDED:
        (void)snprintf(text, sizeof text,
                       "receive flood ended interface=%d seconds=%" PRIu32 " frames=%" PRIu32
                       " dropped=%" PRIu32 " floods=%" PRIu32 " total_seconds=%" PRIu32,
                       index, shown(flood->duration_ms / MSEC_PER_SEC), shown(flood->frames),
                       shown(flood->dropped), flood->floods, shown(flood->total_ms / MSEC_PER_SEC));
        say(CRUX_LOG_INFO);
        break;
    default:
        break;
    }
}

/* The place of an interface, a free one the first time, or NULL. */
static struct watched_interface *place_of(struct net_if *iface)
{
    for (size_t place = 0u; place < ARRAY_SIZE(watched); place++) {
        if (watched[place].iface == NULL) {
            watched[place].iface = iface;
        }
        if (watched[place].iface == iface) {
            return &watched[place];
        }
    }
    return NULL;
}

static void sample(struct k_work *work)
{
    struct net_if *iface;

    for (int index = 1; (iface = net_if_get_by_index(index)) != NULL; index++) {
        if (net_if_l2(iface) != &NET_L2_GET_NAME(ETHERNET) ||
            !net_if_flag_is_set(iface, NET_IF_IPV4)) {
            continue;
        }
        struct watched_interface *place = place_of(iface);

        if (place != NULL) {
            sample_interface(index, iface, place);
        } else if (!left_out) {
            left_out = true;
            (void)snprintf(
                text, sizeof text,
                "receive flood not watched interface=%d: CONFIG_NET_IF_MAX_IPV4_COUNT=%d", index,
                INTERFACES);
            say(CRUX_LOG_WARN);
        }
    }
    (void)k_work_schedule(k_work_delayable_from_work(work), SAMPLE_PERIOD);
}

static K_WORK_DELAYABLE_DEFINE(sample_work, sample);

static int start_sampling(void)
{
    (void)k_work_schedule(&sample_work, SAMPLE_PERIOD);
    return 0;
}

SYS_INIT(start_sampling, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
