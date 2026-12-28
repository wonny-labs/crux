/* SPDX-License-Identifier: Apache-2.0 */
/* The stack of Zephyr's network receive thread holds what an incoming TCP connection needs.
 *
 * With CONFIG_NET_TCP_ISN_RFC6528 a SYN to a listening port makes tcp_conn_new()
 * (subsys/net/ip/tcp.c) compute the initial sequence number in that thread: at the first
 * connection after the start a key from sys_csrand_get(), then a SHA-256 hash, both through PSA
 * Crypto. The test injects that SYN on a dummy interface, as tests/native/tcp_isn does, and reads
 * the thread's high-water mark.
 */
#include <string.h>

#include <psa/crypto.h>
#include <zephyr/kernel.h>
#include <zephyr/net/dummy.h>
#include <zephyr/net/net_context.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_pkt.h>
#include <zephyr/ztest.h>

#include "ipv4.h"
#include "test_entropy.h"

#define LISTEN_PORT 4242
#define PEER_PORT 50001
#define TCP_SYN 0x02
#define TCP_ACK 0x10

/* TF-PSA-Crypto seeds its generator again after this many requests
 * (MBEDTLS_PSA_RNG_RESEED_INTERVAL, a private header), which is its deepest call path. */
#define MBEDTLS_REQUESTS_BEFORE_RESEED 10000

static struct net_in_addr my_addr = {{{192, 0, 2, 1}}};
static struct net_in_addr peer_addr = {{{192, 0, 2, 2}}};
static struct net_if *iface;
static volatile uint8_t sent_flags;
static K_SEM_DEFINE(sent_sem, 0, 1);

static int tester_send(const struct device *dev, struct net_pkt *pkt)
{
    struct net_tcp_hdr th;

    ARG_UNUSED(dev);
    net_pkt_cursor_init(pkt);
    net_pkt_set_overwrite(pkt, true);
    if (net_pkt_skip(pkt, net_pkt_ip_hdr_len(pkt) + net_pkt_ip_opts_len(pkt)) == 0 &&
        net_pkt_read(pkt, &th, sizeof(th)) == 0) {
        sent_flags = th.flags;
        k_sem_give(&sent_sem);
    }
    return 0;
}

static int dev_init(const struct device *dev)
{
    ARG_UNUSED(dev);
    return 0;
}

static void iface_init(struct net_if *net_if)
{
    static uint8_t mac[6] = {0x00, 0x00, 0x5E, 0x00, 0x53, 0x01};

    net_if_set_link_addr(net_if, mac, sizeof(mac), NET_LINK_ETHERNET);
}

static struct dummy_api tester_api = {
    .iface_api.init = iface_init,
    .send = tester_send,
};

NET_DEVICE_INIT(crux_net_rx_stack, "crux_net_rx_stack", dev_init, NULL, NULL, NULL,
                CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &tester_api, DUMMY_L2,
                NET_L2_GET_CTX_TYPE(DUMMY_L2), 127);

static void inject_syn(void)
{
    NET_PKT_DATA_ACCESS_DEFINE(access, struct net_tcp_hdr);
    struct net_tcp_hdr *th;
    struct net_pkt *pkt;

    pkt = net_pkt_alloc_with_buffer(iface, sizeof(struct net_tcp_hdr), NET_AF_INET, NET_IPPROTO_TCP,
                                    K_NO_WAIT);
    zassert_not_null(pkt, "packet");
    zassert_ok(net_ipv4_create(pkt, &peer_addr, &my_addr), "IPv4 header");
    th = (struct net_tcp_hdr *)net_pkt_get_data(pkt, &access);
    zassert_not_null(th, "TCP header");
    memset(th, 0, sizeof(*th));
    th->src_port = net_htons(PEER_PORT);
    th->dst_port = net_htons(LISTEN_PORT);
    th->offset = 5U << 4;
    th->flags = TCP_SYN;
    sys_put_be16(1280U, th->wnd);
    zassert_ok(net_pkt_set_data(pkt, &access), "TCP header data");
    net_pkt_cursor_init(pkt);
    zassert_ok(net_ipv4_finalize(pkt, NET_IPPROTO_TCP), "checksums");
    zassert_ok(net_recv_data(iface, pkt), "net_recv_data");
}

static void find_rx_thread(const struct k_thread *thread, void *found)
{
    const char *name = k_thread_name_get((k_tid_t)thread);

    if (name != NULL && strcmp(name, "rx_q[0]") == 0) {
        *(const struct k_thread **)found = thread;
    }
}

static void accept_cb(struct net_context *context, struct net_sockaddr *addr, net_socklen_t addrlen,
                      int status, void *user_data)
{
    ARG_UNUSED(context);
    ARG_UNUSED(addr);
    ARG_UNUSED(addrlen);
    ARG_UNUSED(status);
    ARG_UNUSED(user_data);
}

ZTEST(net_rx_stack, test_the_first_connection_leaves_a_quarter_of_the_stack)
{
    struct net_sockaddr_in listen_addr = {
        .sin_family = NET_AF_INET, .sin_port = net_htons(LISTEN_PORT), .sin_addr = my_addr};
    const struct k_thread *rx_thread = NULL;
    struct net_context *listener;
    size_t size;
    size_t unused = 0;
    unsigned int reads_before;

    zassert_equal(psa_crypto_init(), PSA_SUCCESS, "psa_crypto_init");
    iface = net_if_get_default();
    zassert_not_null(net_if_ipv4_addr_add(iface, &my_addr, NET_ADDR_MANUAL, 0), "address");
    zassert_ok(net_context_get(NET_AF_INET, NET_SOCK_STREAM, NET_IPPROTO_TCP, &listener),
               "listener");
    zassert_ok(net_context_bind(listener, (struct net_sockaddr *)&listen_addr, sizeof(listen_addr)),
               "bind");
    zassert_ok(net_context_listen(listener, 1), "listen");
    zassert_ok(net_context_accept(listener, accept_cb, K_NO_WAIT, NULL), "accept");

    if (IS_ENABLED(CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS)) {
        uint8_t byte;

        for (int request = 0; request < MBEDTLS_REQUESTS_BEFORE_RESEED; ++request) {
            zassert_equal(psa_generate_random(&byte, sizeof(byte)), PSA_SUCCESS, "random");
        }
    }

    reads_before = crux_test_entropy_reads();
    inject_syn();
    zassert_ok(k_sem_take(&sent_sem, K_SECONDS(10)), "the stack must answer the SYN");
    zassert_equal(sent_flags, TCP_SYN | TCP_ACK, "the answer must be a SYN|ACK, not 0x%x",
                  sent_flags);

    k_thread_foreach(find_rx_thread, &rx_thread);
    zassert_not_null(rx_thread, "the receive thread");
    if (IS_ENABLED(CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS)) {
        zassert_true(crux_test_entropy_reads() > reads_before,
                     "the generator must be seeded again on the SYN");
        zassert_equal_ptr(crux_test_entropy_last_reader(), rx_thread,
                          "the receive thread must be the one that seeds it");
    }
    zassert_ok(k_thread_stack_space_get(rx_thread, &unused), "high-water mark");
    size = rx_thread->stack_info.size;
    TC_PRINT("rx_q[0] stack: %zu of %zu bytes used\n", size - unused, size);
    zassert_true(unused >= size / 4U, "only %zu of %zu bytes of the receive thread stack are left",
                 unused, size);
}

ZTEST_SUITE(net_rx_stack, NULL, NULL, NULL, NULL, NULL);
