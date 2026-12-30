/* SPDX-License-Identifier: Apache-2.0 */
#ifndef DHCP_SERVER_H
#define DHCP_SERVER_H

/*
 * A dummy network interface of the native_sim scenarios whose other end is a small DHCP server: it
 * answers Zephyr's client as RFC 2131 says a server does, or stays silent. Without the loopback
 * interface (CONFIG_NET_LOOPBACK=n) it is the default interface. No address reaches another host.
 *
 * A scenario whose devicetree has the chosen node crux,network-port2 gets a second such interface
 * on that node, with the same server on its other end.
 */

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/sys/atomic.h>

/* An IPv4 address in host byte order. */
#define DHCP_SERVER_IPV4(a, b, c, d)                                                               \
    (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | ((uint32_t)(c) << 8) | (uint32_t)(d))

/* The server's own address, which it also gives as the router. */
#define DHCP_SERVER_ADDRESS DHCP_SERVER_IPV4(203, 0, 113, 1)

/* What the server does and gives. It is on from the start of the program, with a lease of 300 s for
 * 203.0.113.50. */
struct dhcp_server {
    bool on;
    uint32_t address;
    uint32_t second_address; /* on the second interface; 0 gives it no answer */
    uint32_t netmask;        /* on both, 255.255.255.0 at the start */
    uint32_t lease_s;
    uint32_t t1_s;
    uint32_t t2_s;
};
extern struct dhcp_server dhcp_server;

/* The messages of the client, whether the server is on or not. */
extern atomic_t dhcp_server_discovers;
extern atomic_t dhcp_server_requests;

/* The other IPv4 packets that the device sent, on the first interface and on the second one. */
extern atomic_t dhcp_server_others[2];

#endif
