/* SPDX-License-Identifier: Apache-2.0 */

/* Start-up with the Ethernet link down. The image has the network configuration lines of the base
 * image: Zephyr's network configuration library sets the static address from a SYS_INIT at the
 * APPLICATION level, priority CONFIG_NET_CONFIG_INIT_PRIO, before main(). It waits for the
 * interface to come up for up to CONFIG_NET_CONFIG_INIT_TIMEOUT seconds (Zephyr v4.5.0
 * subsys/net/lib/config/init.c, net_config_init_by_iface()). An earlier SYS_INIT of this test turns
 * the carrier of the loopback interface off, as a board without a cable has it, and a later one
 * records the uptime at which the initialisation ended.
 *
 * The cases: the initialisation ended within START_LIMIT_MS with the link still down, so a missing
 * cable does not delay main(); and the static address is on the interface and a TCP socket can bind
 * and listen on it, so a listener of the product can open while the link is down.
 *
 * What this scenario cannot show: an Ethernet driver, a PHY or a cable inserted later; the board's
 * own link-up time. */

#include <errno.h>
#include <stdint.h>

#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/net/socket.h>
#include <zephyr/ztest.h>

/* The longest start-up that counts as not waiting for the link. */
#define START_LIMIT_MS 2000
/* A port that nothing else in the image uses. */
#define TEST_PORT 4443

/* The SYS_INIT priorities below must stay on each side of the library's (95 by default). */
BUILD_ASSERT(90 < CONFIG_NET_CONFIG_INIT_PRIO, "the carrier must go off before the library runs");
BUILD_ASSERT(99 > CONFIG_NET_CONFIG_INIT_PRIO, "the uptime must be read after the library ran");

static int64_t initialised_ms = -1;

static int carrier_off(void)
{
    net_if_carrier_off(net_if_get_default());
    return 0;
}

SYS_INIT(carrier_off, APPLICATION, 90);

static int record_uptime(void)
{
    initialised_ms = k_uptime_get();
    return 0;
}

SYS_INIT(record_uptime, APPLICATION, 99);

ZTEST(link_down, test_01_start_does_not_wait_for_the_link)
{
    struct net_if *iface = net_if_get_default();

    zassert_not_null(iface);
    zassert_false(net_if_is_carrier_ok(iface), "the carrier came back on: the link was not down");
    zassert_false(net_if_is_up(iface), "the interface is running: the link was not down");
    zassert_true(initialised_ms >= 0, "the uptime was not recorded");
    zassert_true(initialised_ms < START_LIMIT_MS, "the start waited %lld ms for the link",
                 (long long)initialised_ms);
}

ZTEST(link_down, test_02_the_static_address_is_bound_while_the_link_is_down)
{
    struct net_in_addr address;
    struct net_if *found = NULL;

    zassert_ok(net_addr_pton(NET_AF_INET, CONFIG_NET_CONFIG_MY_IPV4_ADDR, &address));
    zassert_not_null(net_if_ipv4_addr_lookup(&address, &found), "the static address is not set");
    zassert_equal(net_if_get_default(), found, "the static address is on another interface");

    const int fd = zsock_socket(NET_AF_INET, NET_SOCK_STREAM, NET_IPPROTO_TCP);

    zassert_true(fd >= 0, "socket failed: %d", errno);

    struct net_sockaddr_in local = {
        .sin_family = NET_AF_INET,
        .sin_port = net_htons(TEST_PORT),
        .sin_addr = address,
    };
    const int bound = zsock_bind(fd, (struct net_sockaddr *)&local, sizeof(local));
    const int bind_error = errno;
    const int listening = bound == 0 ? zsock_listen(fd, 1) : -1;

    (void)zsock_close(fd);
    zassert_ok(bound, "bind to the static address failed: %d", bind_error);
    zassert_ok(listening, "listen on the static address failed");
}

ZTEST_SUITE(link_down, NULL, NULL, NULL, NULL, NULL);
