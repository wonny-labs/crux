/* SPDX-License-Identifier: Apache-2.0 */

/*
 * What a flood of received frames does to a device with the framework, on native_sim: the control
 * thread of an application keeps its period, the supervisor keeps feeding the watchdog, the health
 * of the network does not change, the log gets two lines, and the network answers again within a
 * second.
 *
 * The processor time of a frame is an input here (src/flood_ethernet.h). The scenario shows that
 * the parts work together while that time leaves room for them. When it does not, they stop, and
 * with CONFIG_CRUX_NETIF_RECEIVE_LIMIT, which the scenario network_flood.receive_limit sets, they
 * go on. It says nothing about the rate that a board withstands.
 */

#include "flood_ethernet.h"
#include "scenario.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <crux/app.h>
#include <posix_board_if.h>
#include <zephyr/drivers/serial/uart_emul.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/net/ethernet.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_pkt.h>
#include <zephyr/net/socket.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/ztest.h>

#define LOG_UART DEVICE_DT_GET(DT_NODELABEL(logging_test))

/* 100 Mbit/s of the smallest frames: 64 bytes, and 20 bytes of preamble and gap. */
#define LINE_RATE 148810u
#define FRAME_COST_US 2u
#define FLOOD_MS 5000u
#define BACKGROUND_RATE 100u
#define RECOVERY_MS 1000

#define CONTROL_PERIOD_MS 10
#define CONTROL_PRIORITY 3
#define SERVICE_PRIORITY 11
#define SERVICE_PORT 7777u
#define CLOSED_PORT 9u
#define PEER_PORT 50000u

/* Documentation addresses (RFC 5737, RFC 7042). */
static const uint8_t device_mac[6] = {0x00, 0x00, 0x5E, 0x00, 0x53, 0x01};
static const uint8_t peer_mac[6] = {0x00, 0x00, 0x5E, 0x00, 0x53, 0x02};
static const uint8_t device_ip[4] = {192, 0, 2, 1};
static const uint8_t peer_ip[4] = {192, 0, 2, 2};
static const uint8_t other_ip[4] = {192, 0, 2, 77};

/* ---- Frames ---- */

#define ETHERTYPE_IPV4 0x0800u
#define ETHERTYPE_ARP 0x0806u
#define ETHERTYPE_EXPERIMENTAL 0x88B5u /* IEEE 802, local experimental EtherType 1 */
#define ARP_REQUEST 1u
#define ARP_REPLY 2u
#define ARP_OPERATION 20u /* offsets in a frame */
#define ARP_SENDER_IP 28u
#define ARP_TARGET_IP 38u
#define UDP_SOURCE_PORT 34u

static void ethernet_header(uint8_t frame[FLOOD_FRAME_BYTES], const uint8_t to[6], uint16_t type)
{
    memset(frame, 0, FLOOD_FRAME_BYTES);
    memcpy(&frame[0], to, 6u);
    memcpy(&frame[6], peer_mac, 6u);
    sys_put_be16(type, &frame[12]);
}

static void arp_frame(uint8_t frame[FLOOD_FRAME_BYTES], const uint8_t to[6], uint16_t operation,
                      const uint8_t sender_ip[4], const uint8_t target_ip[4])
{
    ethernet_header(frame, to, ETHERTYPE_ARP);
    sys_put_be16(1u, &frame[14]);
    sys_put_be16(ETHERTYPE_IPV4, &frame[16]);
    frame[18] = 6u;
    frame[19] = 4u;
    sys_put_be16(operation, &frame[ARP_OPERATION]);
    memcpy(&frame[22], peer_mac, 6u);
    memcpy(&frame[ARP_SENDER_IP], sender_ip, 4u);
    memcpy(&frame[ARP_TARGET_IP], target_ip, 4u);
}

/* A UDP datagram of 18 bytes with no UDP checksum, which IPv4 allows. */
static void udp_frame(uint8_t frame[FLOOD_FRAME_BYTES], const uint8_t to[6], const uint8_t to_ip[4],
                      uint16_t port)
{
    uint32_t sum = 0u;

    ethernet_header(frame, to, ETHERTYPE_IPV4);
    frame[14] = 0x45u;
    sys_put_be16(46u, &frame[16]);
    frame[22] = 64u;
    frame[23] = 17u;
    memcpy(&frame[26], peer_ip, 4u);
    memcpy(&frame[30], to_ip, 4u);
    for (size_t index = 14u; index < 34u; index += 2u) {
        sum += sys_get_be16(&frame[index]);
    }
    sum = (sum & 0xFFFFu) + (sum >> 16);
    sum = (sum & 0xFFFFu) + (sum >> 16);
    sys_put_be16((uint16_t)~sum, &frame[24]);
    sys_put_be16(PEER_PORT, &frame[UDP_SOURCE_PORT]);
    sys_put_be16(port, &frame[36]);
    sys_put_be16(26u, &frame[38]);
}

/* ---- The peer: it answers ARP requests and sees the answers of the service. ---- */

static K_SEM_DEFINE(answered, 0, 1);

void flood_ethernet_sent(const uint8_t *frame, size_t length)
{
    const uint16_t type = length >= 42u ? sys_get_be16(&frame[12]) : 0u;

    if (type == ETHERTYPE_ARP && sys_get_be16(&frame[ARP_OPERATION]) == ARP_REQUEST &&
        memcmp(&frame[ARP_TARGET_IP], peer_ip, 4u) == 0) {
        uint8_t reply[FLOOD_FRAME_BYTES];

        arp_frame(reply, device_mac, ARP_REPLY, peer_ip, device_ip);
        (void)flood_ethernet_receive(reply, sizeof reply);
    } else if (type == ETHERTYPE_IPV4 && frame[23] == 17u &&
               sys_get_be16(&frame[UDP_SOURCE_PORT]) == SERVICE_PORT) {
        k_sem_give(&answered);
    }
}

/* ---- The network service of the device: a UDP echo below the application, as management is. ----
 */

static void service_run(void *unused0, void *unused1, void *unused2)
{
    ARG_UNUSED(unused0);
    ARG_UNUSED(unused1);
    ARG_UNUSED(unused2);
    struct net_sockaddr_in address = {.sin_family = NET_AF_INET,
                                      .sin_port = net_htons(SERVICE_PORT)};
    const int listener = zsock_socket(NET_AF_INET, NET_SOCK_DGRAM, NET_IPPROTO_UDP);

    if (listener < 0 ||
        zsock_bind(listener, (struct net_sockaddr *)&address, sizeof address) != 0) {
        return;
    }
    for (;;) {
        uint8_t data[64];
        struct net_sockaddr_in from;
        net_socklen_t from_length = sizeof from;
        const ssize_t got = zsock_recvfrom(listener, data, sizeof data, 0,
                                           (struct net_sockaddr *)&from, &from_length);

        if (got > 0) {
            (void)zsock_sendto(listener, data, (size_t)got, 0, (struct net_sockaddr *)&from,
                               from_length);
        }
    }
}

static K_THREAD_STACK_DEFINE(service_stack, 4096);
static struct k_thread service_thread;

/* The time until the service answers, asked again every 50 ms, or -1 after ten seconds. */
static int64_t answer_time_ms(void)
{
    const int64_t begin = k_uptime_get();
    uint8_t request[FLOOD_FRAME_BYTES];

    udp_frame(request, device_mac, device_ip, SERVICE_PORT);
    k_sem_reset(&answered);
    while (k_uptime_get() - begin < 10000) {
        (void)flood_ethernet_receive(request, sizeof request);
        if (k_sem_take(&answered, K_MSEC(50)) == 0) {
            return k_uptime_get() - begin;
        }
    }
    return -1;
}

/* ---- The application: one control thread with a fixed period and a watchdog channel. ---- */

static crux_app_context_t *application;
static crux_app_channel_t control_channel;
static atomic_t control_ends;
static atomic_t control_periods;
static atomic_t control_worst_us;
static atomic_t control_load_us; /* the processor time of the thread in each period */
static atomic_t control_worst_burst;

/* The work of a period. The driver may read one frame in each tick of it, so what counts is the
 * frames beyond that. */
static void control_job(void)
{
    const uint32_t frames = flood_ethernet_frames_read();
    const int64_t begin = k_uptime_ticks();

    /* Unlike k_busy_wait(), this leaves out the time that other threads take meanwhile. */
    posix_cpu_hold((uint32_t)atomic_get(&control_load_us));

    const int64_t burst =
        (int64_t)(flood_ethernet_frames_read() - frames) - (k_uptime_ticks() - begin);

    if (burst > atomic_get(&control_worst_burst)) {
        (void)atomic_set(&control_worst_burst, (atomic_val_t)burst);
    }
}

static void control_run(void *unused0, void *unused1, void *unused2)
{
    ARG_UNUSED(unused0);
    ARG_UNUSED(unused1);
    ARG_UNUSED(unused2);
    int64_t next = k_uptime_ticks();

    while (atomic_get(&control_ends) == 0) {
        next += k_ms_to_ticks_ceil64(CONTROL_PERIOD_MS);
        k_sleep(K_TIMEOUT_ABS_TICKS(next));
        const int64_t late = k_uptime_ticks() - next;
        const atomic_val_t late_us = late > 0 ? (atomic_val_t)k_ticks_to_us_ceil64(late) : 0;

        if (late_us > atomic_get(&control_worst_us)) {
            (void)atomic_set(&control_worst_us, late_us);
        }
        control_job();
        (void)atomic_inc(&control_periods);
        crux_app_channel_feed(application, control_channel);
    }
}

static K_THREAD_STACK_DEFINE(control_stack, 2048);
static struct k_thread control_thread;

static int app_init(crux_app_context_t *context)
{
    application = context;
    return crux_app_channel_register(context, "control", 1000u, &control_channel) == CRUX_APP_OK
               ? 0
               : -1;
}

static int app_start(crux_app_context_t *context)
{
    ARG_UNUSED(context);
    (void)k_thread_create(&control_thread, control_stack, K_THREAD_STACK_SIZEOF(control_stack),
                          control_run, NULL, NULL, NULL, K_PRIO_PREEMPT(CONTROL_PRIORITY), 0,
                          K_NO_WAIT);
    return 0;
}

static int app_stop(crux_app_context_t *context, crux_app_stop_reason_t reason)
{
    ARG_UNUSED(context);
    ARG_UNUSED(reason);
    (void)atomic_set(&control_ends, 1);
    return k_thread_join(&control_thread, K_MSEC(500));
}

static void app_safe_state(crux_app_context_t *context)
{
    ARG_UNUSED(context);
}

static const crux_app_t app = {
    .init = app_init, .start = app_start, .stop = app_stop, .safe_state = app_safe_state};

/* ---- The log ---- */

static char log_text[16384];
static size_t log_length;

static void read_log(void)
{
    log_flush();
    log_length += uart_emul_get_tx_data(LOG_UART, (uint8_t *)&log_text[log_length],
                                        (uint32_t)(sizeof log_text - 1u - log_length));
    log_text[log_length] = '\0';
}

static unsigned int lines_with(const char *text)
{
    unsigned int found = 0u;

    for (const char *at = strstr(log_text, text); at != NULL; at = strstr(at + 1, text)) {
        found++;
    }
    return found;
}

static unsigned int all_lines(void)
{
    return lines_with("\n");
}

/* The number after name in the last line about the end of a flood. */
static unsigned long last_end(const char *name)
{
    const char *line = NULL;

    for (const char *at = strstr(log_text, "receive flood ended"); at != NULL;
         at = strstr(at + 1, "receive flood ended")) {
        line = at;
    }
    const char *value = line != NULL ? strstr(line, name) : NULL;

    zassert_not_null(value, "no %s in the end of a flood", name);
    return strtoul(value + strlen(name), NULL, 10);
}

/* ---- The tests ---- */

static void expect_healthy(const char *when)
{
    zassert_equal(crux_app_framework_state(application), CRUX_FRAMEWORK_STATE_OPERATIONAL, "%s",
                  when);
    zassert_equal(crux_app_service_health(application, CRUX_FRAMEWORK_SERVICE_NETWORK),
                  CRUX_FRAMEWORK_HEALTH_HEALTHY, "%s", when);
}

static void *start_device(void)
{
    struct net_if *iface = net_if_get_default();
    struct net_in_addr address;
    struct net_in_addr netmask = {{{255, 255, 255, 0}}};

    /* A watchdog reset restarts the process, and the tests must not pass in a second boot. */
    zassert_equal(scenario_boot_number(), 1, "the device was reset");
    memcpy(address.s4_addr, device_ip, sizeof device_ip);
    zassert_not_null(net_if_ipv4_addr_add(iface, &address, NET_ADDR_MANUAL, 0));
    zassert_true(net_if_ipv4_set_netmask_by_addr(iface, &address, &netmask));
    (void)k_thread_create(&service_thread, service_stack, K_THREAD_STACK_SIZEOF(service_stack),
                          service_run, NULL, NULL, NULL, K_PRIO_PREEMPT(SERVICE_PRIORITY), 0,
                          K_NO_WAIT);
    zassert_equal(crux_framework_start(&app), CRUX_FRAMEWORK_OK);
    k_msleep(3000);
    read_log();
    return NULL;
}

/* The image has IPv4 for one interface. The conduit has no IPv4 and takes no place, and the log
 * says once that the spare interface has none. */
ZTEST(network_flood, test_0_an_interface_without_a_place_is_named_once)
{
    const int conduit = net_if_get_by_iface(flood_ethernet_conduit());
    const int flooded = net_if_get_by_iface(net_if_get_default());
    const int spare = net_if_get_by_iface(flood_ethernet_spare());
    char expected[64];

    zassert_true(conduit < flooded && flooded < spare, "%d %d %d", conduit, flooded, spare);
    (void)snprintf(expected, sizeof expected, "receive flood not watched interface=%d:", spare);
    zassert_equal(lines_with(expected), 1u, "%s", log_text);
    zassert_equal(lines_with("receive flood"), 1u, "%s", log_text);
}

ZTEST(network_flood, test_1_normal_traffic_is_no_flood)
{
    uint8_t frame[FLOOD_FRAME_BYTES];

    read_log();
    const unsigned int before = all_lines();

    expect_healthy("before a flood");
    arp_frame(frame, (const uint8_t[]){0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, ARP_REQUEST, peer_ip,
              other_ip);
    flood_ethernet_start(frame, (flood_load_t){CONFIG_CRUX_NETIF_FLOOD_FRAMES_PER_S * 9u / 10u,
                                               FRAME_COST_US, 20000u});
    const int64_t answer = answer_time_ms();

    zassert_between_inclusive(answer, 0, 50, "answer after %lld ms", (long long)answer);
    k_msleep(20000);
    read_log();
    zassert_equal(all_lines(), before, "%s", log_text);
}

/* The essential functions go on, the log gets two lines, and the network comes back by itself. */
static void flood_case(const char *kind, const uint8_t frame[FLOOD_FRAME_BYTES])
{
    struct k_mem_slab *packets;

    read_log();
    const unsigned int before = all_lines();
    const unsigned int started = lines_with("receive flood started");
    const uint32_t overruns = flood_ethernet_overruns();

    (void)atomic_set(&control_worst_us, 0);
    (void)atomic_set(&control_periods, 0);
    flood_ethernet_start(frame, (flood_load_t){LINE_RATE, FRAME_COST_US, FLOOD_MS});
    k_msleep(FLOOD_MS - 100);
    expect_healthy(kind);
    k_msleep(100);
    const long periods = atomic_get(&control_periods);
    const long worst_us = atomic_get(&control_worst_us);

    flood_ethernet_start(frame, (flood_load_t){BACKGROUND_RATE, FRAME_COST_US, 14000u});
    const int64_t answer = answer_time_ms();

    k_msleep(15000);
    read_log();
    TC_PRINT("%s: control periods=%ld worst late=%ld us, answer after %lld ms, frames=%lu "
             "dropped=%lu overruns=%u\n",
             kind, periods, worst_us, (long long)answer, last_end("frames="), last_end("dropped="),
             flood_ethernet_overruns() - overruns);

    zassert_true(periods >= (long)(FLOOD_MS / CONTROL_PERIOD_MS) - 1, "%ld periods", periods);
    zassert_true(worst_us <= 1000, "the control thread ran %ld us late", worst_us);
    zassert_between_inclusive(answer, 0, RECOVERY_MS, "answer after %lld ms", (long long)answer);
    expect_healthy(kind);

    /* Two lines for 744,050 frames, and nothing else. */
    zassert_equal(lines_with("receive flood started"), started + 1u, "%s", log_text);
    zassert_equal(lines_with("receive flood ended"), started + 1u, "%s", log_text);
    zassert_equal(all_lines(), before + 2u, "%s", log_text);
    zassert_between_inclusive(last_end(" seconds="), 5ul, 6ul);
    const unsigned long sent =
        LINE_RATE * (FLOOD_MS / 1000u) - (flood_ethernet_overruns() - overruns);

    zassert_between_inclusive(last_end("frames="), sent / 100ul * 98ul, sent + 100ul);
    zassert_equal(last_end("floods="), started + 1u);

    net_pkt_get_info(&packets, NULL, NULL, NULL);
    zassert_equal(k_mem_slab_num_used_get(packets), 0u, "packets are not free");
}

ZTEST(network_flood, test_2_broadcast_flood)
{
    uint8_t frame[FLOOD_FRAME_BYTES];

    arp_frame(frame, (const uint8_t[]){0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, ARP_REQUEST, peer_ip,
              other_ip);
    flood_case("broadcast", frame);
}

ZTEST(network_flood, test_3_multicast_flood)
{
    uint8_t frame[FLOOD_FRAME_BYTES];

    udp_frame(frame, (const uint8_t[]){0x01, 0x00, 0x5E, 0x00, 0x00, 0xFB},
              (const uint8_t[]){224, 0, 0, 251}, 5353u);
    flood_case("multicast", frame);
}

ZTEST(network_flood, test_4_flood_to_the_device)
{
    uint8_t frame[FLOOD_FRAME_BYTES];

    udp_frame(frame, device_mac, device_ip, CLOSED_PORT);
    flood_case("to the device", frame);
}

/* A frame that costs the receive thread more time than the rate leaves. */
static enum net_verdict costly_frame(struct net_if *iface, uint16_t type, struct net_pkt *packet)
{
    ARG_UNUSED(iface);
    ARG_UNUSED(type);
    posix_cpu_hold(10u);
    net_pkt_unref(packet);
    return NET_OK;
}

NET_L3_REGISTER(&NET_L2_GET_NAME(ETHERNET), costly, ETHERTYPE_EXPERIMENTAL, costly_frame);

static void broadcast_frame(uint8_t frame[FLOOD_FRAME_BYTES], uint16_t type)
{
    ethernet_header(frame, (const uint8_t[]){0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, type);
}

#ifdef CONFIG_CRUX_NETIF_RECEIVE_LIMIT

#define CONTROL_LOAD_US 3000
#define TICK_US ((long)(USEC_PER_SEC / CONFIG_SYS_CLOCK_TICKS_PER_SEC))

/* The frames take more than all the processor time, for longer than the watchdog and the channel of
 * the control thread wait. The thread still gets its time in every period, because the driver finds
 * no free packet once it has read CONFIG_NET_PKT_RX_COUNT frames. */
static void overload_case(uint32_t driver_cost_us, const char *kind, uint16_t type)
{
    const long most_frames = CONFIG_NET_PKT_RX_COUNT + 1;
    uint8_t frame[FLOOD_FRAME_BYTES];
    struct k_mem_slab *packets;

    broadcast_frame(frame, type);
    (void)atomic_set(&control_load_us, CONTROL_LOAD_US);
    k_msleep(2 * CONTROL_PERIOD_MS);
    const uint32_t overruns = flood_ethernet_overruns();

    (void)atomic_set(&control_worst_us, 0);
    (void)atomic_set(&control_worst_burst, 0);
    (void)atomic_set(&control_periods, 0);
    flood_ethernet_start(frame, (flood_load_t){LINE_RATE, driver_cost_us, FLOOD_MS});
    k_msleep(FLOOD_MS);
    const long periods = atomic_get(&control_periods);
    const long worst_us = atomic_get(&control_worst_us);
    const long burst = atomic_get(&control_worst_burst);
    const int64_t answer = answer_time_ms();

    (void)atomic_set(&control_load_us, 0);
    TC_PRINT("overload in %s: control periods=%ld worst late=%ld us, burst=%ld frames, answer "
             "after %lld ms, overruns=%u\n",
             kind, periods, worst_us, burst, (long long)answer,
             flood_ethernet_overruns() - overruns);

    zassert_true(flood_ethernet_overruns() - overruns > LINE_RATE, "this was no overload");
    zassert_true(periods >= (long)(FLOOD_MS / CONTROL_PERIOD_MS) - 1, "%ld periods", periods);
    zassert_true(worst_us <= most_frames * (long)driver_cost_us + 2 * TICK_US,
                 "the control thread ran %ld us late", worst_us);
    zassert_true(burst <= most_frames, "the driver read %ld frames at once", burst);
    zassert_between_inclusive(answer, 0, RECOVERY_MS, "answer after %lld ms", (long long)answer);
    expect_healthy(kind);
    k_msleep(100);
    net_pkt_get_info(&packets, NULL, NULL, NULL);
    zassert_equal(k_mem_slab_num_used_get(packets), 0u, "packets are not free");
}

ZTEST(network_flood, test_5_the_control_thread_goes_on_when_the_stack_is_overloaded)
{
    overload_case(5u, "the stack", ETHERTYPE_EXPERIMENTAL);
}

ZTEST(network_flood, test_6_the_control_thread_goes_on_when_the_driver_is_overloaded)
{
    overload_case(10u, "the driver", ETHERTYPE_ARP);
}

#else

/* The control thread starves while the frames take all the processor time, which shows that the
 * checks above can fail, and that nothing in the device prevents it without
 * CONFIG_CRUX_NETIF_RECEIVE_LIMIT. The time is short enough for the watchdog. */
ZTEST(network_flood, test_5_frames_that_take_all_the_time_stop_the_control_thread)
{
    uint8_t frame[FLOOD_FRAME_BYTES];

    broadcast_frame(frame, ETHERTYPE_EXPERIMENTAL);
    (void)atomic_set(&control_worst_us, 0);
    flood_ethernet_start(frame, (flood_load_t){LINE_RATE, 5u, 300u});
    k_msleep(1000);
    const long worst_us = atomic_get(&control_worst_us);

    TC_PRINT("overload: worst late=%ld us\n", worst_us);
    zassert_true(worst_us > 100000, "only %ld us late", worst_us);
    zassert_between_inclusive(answer_time_ms(), 0, RECOVERY_MS);
    expect_healthy("after the overload");
}

#endif

ZTEST_SUITE(network_flood, NULL, start_device, NULL, NULL, NULL);
