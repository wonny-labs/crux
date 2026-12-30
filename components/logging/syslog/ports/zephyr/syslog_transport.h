/* SPDX-License-Identifier: Apache-2.0 */
/* Private to the remote syslog output on Zephyr: the one TLS connection. syslog_tls_wolfssl.c
 * implements it; tests/logging/zephyr/syslog has a fake.
 *
 * Only the sending thread calls these. Each returns within a time limit of its own, whatever the
 * server does. The connection accepts no TLS version below 1.2, never sends in clear text, and
 * keeps no session for the next one. */
#ifndef CRUX_SYSLOG_TRANSPORT_H
#define CRUX_SYSLOG_TRANSPORT_H

#include "syslog_core.h"

/* Connects, and checks the server against the target before it returns NONE. Any other result
 * leaves nothing open. host gets the device's address on the connection, or stays as it is. The
 * target stays as it is until the close. */
crux_syslog_error_t crux_syslog_transport_open(const crux_syslog_target_t *target, uint8_t host[4]);

/* Sends all bytes. It first looks whether the server has ended the connection, because a message
 * that is sent after that is lost without an error. After an error, only close follows. */
crux_syslog_error_t crux_syslog_transport_send(const void *data, size_t length);

/* Tells the server that the connection ends, if it still takes that, and frees everything. */
void crux_syslog_transport_close(void);

#endif
