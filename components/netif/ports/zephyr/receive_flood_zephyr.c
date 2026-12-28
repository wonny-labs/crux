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
/* Zephyr holds IPv4 on this many interfaces, and Crux serves no other. */
#define INTERFACES CONFIG_NET_IF_MAX_IPV4_COUNT

BUILD_ASSERT(CONFIG_CRUX_NETIF_FLOOD_FRAMES_PER_S > 0, "the product states the rate of a flood");

struct watched_interface {
    bool refused; /* its driver has no counters, which is said once */
    receive_flood_t flood;
};

/* All of it belongs to the work item. The statistics and the text are too large for the default
 * stack of the system work queue. */
static struct watched_interface watched[INTERFACES];
static struct net_stats_eth statistics;
static char text[160];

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
    /* Zephyr counts each frame in one of the three. An unknown protocol is no error there. */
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

static void sample(struct k_work *work)
{
    size_t used = 0u;

    for (int index = 1; used < ARRAY_SIZE(watched); index++) {
        struct net_if *iface = net_if_get_by_index(index);

        if (iface == NULL) {
            break;
        }
        if (net_if_l2(iface) == &NET_L2_GET_NAME(ETHERNET)) {
            sample_interface(index, iface, &watched[used]);
            used++;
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
