/* SPDX-License-Identifier: Apache-2.0 */
#include "flood_ethernet.h"

#include <errno.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/net/ethernet.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_pkt.h>

#define RING_FRAMES 6u
#define TICK_US 10u
#define DRIVER_PRIORITY 2

static struct net_if *interface;
static struct net_stats_eth statistics;

/* The state that the interrupt and the driver thread share. */
static struct k_spinlock lock;
static uint8_t flood_frame[FLOOD_FRAME_BYTES];
static uint8_t single_frame[NET_ETH_MAX_FRAME_SIZE];
static size_t single_length;
static uint32_t ring; /* frames of the flood that wait */
static uint32_t overruns;
static flood_load_t load;
static uint32_t due; /* the part of a frame that is due, in millionths */
static bool unmasked = true;

static K_SEM_DEFINE(received, 0, 1);
static atomic_t frames_read;
static uint8_t sent_frame[NET_ETH_MAX_FRAME_SIZE];

/* Under the lock: the interrupt, which masks itself until the thread has emptied the ring. */
static void raise_interrupt(void)
{
    if (unmasked && (ring > 0u || single_length > 0u)) {
        unmasked = false;
        k_sem_give(&received);
    }
}

static void line_tick(struct k_timer *timer)
{
    ARG_UNUSED(timer);
    const k_spinlock_key_t key = k_spin_lock(&lock);

    due += load.frames_per_s * TICK_US;
    while (due >= USEC_PER_SEC) {
        due -= USEC_PER_SEC;
        if (ring < RING_FRAMES) {
            ring++;
        } else {
            overruns++;
        }
    }
    raise_interrupt();
    k_spin_unlock(&lock, key);
}

static K_TIMER_DEFINE(line, line_tick, NULL);

static void line_silent(struct k_timer *timer)
{
    ARG_UNUSED(timer);
    k_timer_stop(&line);
}

static K_TIMER_DEFINE(line_end, line_silent, NULL);

void flood_ethernet_start(const uint8_t frame[FLOOD_FRAME_BYTES], flood_load_t wanted)
{
    const k_spinlock_key_t key = k_spin_lock(&lock);

    memcpy(flood_frame, frame, sizeof flood_frame);
    load = wanted;
    due = 0u;
    k_spin_unlock(&lock, key);
    k_timer_start(&line, K_USEC(TICK_US), K_USEC(TICK_US));
    k_timer_start(&line_end, K_MSEC(wanted.duration_ms), K_NO_WAIT);
}

bool flood_ethernet_receive(const uint8_t *frame, size_t length)
{
    const k_spinlock_key_t key = k_spin_lock(&lock);
    const bool taken = single_length == 0u && length <= sizeof single_frame;

    if (taken) {
        memcpy(single_frame, frame, length);
        single_length = length;
        raise_interrupt();
    }
    k_spin_unlock(&lock, key);
    return taken;
}

uint32_t flood_ethernet_overruns(void)
{
    return overruns;
}

uint32_t flood_ethernet_frames_read(void)
{
    return (uint32_t)atomic_get(&frames_read);
}

/* Read one frame: 1 for a frame, 0 for an empty ring, -ENOMEM without a packet buffer, which drops
 * the frame. */
static int read_frame(void)
{
    static uint8_t frame[NET_ETH_MAX_FRAME_SIZE];
    size_t length = 0u;
    k_spinlock_key_t key = k_spin_lock(&lock);

    if (single_length > 0u) {
        length = single_length;
        memcpy(frame, single_frame, length);
        single_length = 0u;
    } else if (ring > 0u) {
        length = sizeof flood_frame;
        memcpy(frame, flood_frame, length);
        ring--;
    }
    k_spin_unlock(&lock, key);
    if (length == 0u) {
        return 0;
    }
    (void)atomic_inc(&frames_read);
    if (load.cost_us > 0u) {
        k_busy_wait(load.cost_us);
    }
    struct net_pkt *packet =
        net_pkt_rx_alloc_with_buffer(interface, length, NET_AF_UNSPEC, 0, K_NO_WAIT);

    if (packet == NULL) {
        statistics.errors.rx++;
        return -ENOMEM;
    }
    if (net_pkt_write(packet, frame, length) != 0 || net_recv_data(interface, packet) < 0) {
        net_pkt_unref(packet);
        statistics.errors.rx++;
    }
    return 1;
}

static void driver_run(void *unused0, void *unused1, void *unused2)
{
    ARG_UNUSED(unused0);
    ARG_UNUSED(unused1);
    ARG_UNUSED(unused2);
    for (;;) {
        (void)k_sem_take(&received, K_FOREVER);
        for (;;) {
            const int result = read_frame();

            if (result == 0) {
                break;
            }
            if (result == -ENOMEM) {
                k_sleep(K_TICKS(1));
            }
        }
        const k_spinlock_key_t key = k_spin_lock(&lock);

        unmasked = true;
        raise_interrupt();
        k_spin_unlock(&lock, key);
    }
}

K_THREAD_DEFINE(flood_driver, 2048, driver_run, NULL, NULL, NULL, K_PRIO_COOP(DRIVER_PRIORITY), 0,
                0);

static int driver_send(const struct device *device, struct net_pkt *packet)
{
    const size_t length = net_pkt_get_len(packet);

    ARG_UNUSED(device);
    if (length > sizeof sent_frame || net_pkt_read(packet, sent_frame, length) != 0) {
        return -EIO;
    }
    flood_ethernet_sent(sent_frame, length);
    return 0;
}

static struct net_stats_eth *driver_statistics(const struct device *device, struct net_if *iface)
{
    ARG_UNUSED(device);
    ARG_UNUSED(iface);
    return &statistics;
}

static void interface_init(struct net_if *iface)
{
    /* A documentation address (RFC 7042). */
    static uint8_t address[NET_ETH_ADDR_LEN] = {0x00, 0x00, 0x5E, 0x00, 0x53, 0x01};

    interface = iface;
    net_if_set_default(iface);
    (void)net_if_set_link_addr(iface, address, sizeof address, NET_LINK_ETHERNET);
    ethernet_init(iface);
}

static const struct ethernet_api driver_api = {
    .iface_api.init = interface_init,
    .send = driver_send,
    .get_stats = driver_statistics,
};

static int no_send(const struct device *device, struct net_pkt *packet)
{
    ARG_UNUSED(device);
    ARG_UNUSED(packet);
    return -ENETDOWN;
}

static struct net_if *conduit;
static struct net_if *spare;

static void conduit_init(struct net_if *iface)
{
    static uint8_t address[NET_ETH_ADDR_LEN] = {0x00, 0x00, 0x5E, 0x00, 0x53, 0x03};

    conduit = iface;
    (void)net_if_set_link_addr(iface, address, sizeof address, NET_LINK_ETHERNET);
    ethernet_init(iface);
    net_if_flag_clear(iface, NET_IF_IPV4);
    net_if_carrier_off(iface);
}

static void spare_init(struct net_if *iface)
{
    static uint8_t address[NET_ETH_ADDR_LEN] = {0x00, 0x00, 0x5E, 0x00, 0x53, 0x04};

    spare = iface;
    (void)net_if_set_link_addr(iface, address, sizeof address, NET_LINK_ETHERNET);
    ethernet_init(iface);
    net_if_carrier_off(iface);
}

struct net_if *flood_ethernet_conduit(void)
{
    return conduit;
}

struct net_if *flood_ethernet_spare(void)
{
    return spare;
}

static const struct ethernet_api conduit_api = {.iface_api.init = conduit_init, .send = no_send};
static const struct ethernet_api spare_api = {.iface_api.init = spare_init, .send = no_send};

/* The linker sorts the interfaces by these names: the conduit is before the flooded interface, and
 * the spare one is after it. */
ETH_NET_DEVICE_INIT(a_conduit, "a_conduit", NULL, NULL, NULL, NULL, CONFIG_ETH_INIT_PRIORITY,
                    &conduit_api, NET_ETH_MTU);
ETH_NET_DEVICE_INIT(z_spare, "z_spare", NULL, NULL, NULL, NULL, CONFIG_ETH_INIT_PRIORITY,
                    &spare_api, NET_ETH_MTU);
ETH_NET_DEVICE_INIT(flood_ethernet, "flood_ethernet", NULL, NULL, NULL, NULL,
                    CONFIG_ETH_INIT_PRIORITY, &driver_api, NET_ETH_MTU);
