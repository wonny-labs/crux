/* SPDX-License-Identifier: Apache-2.0 */
/* Private to the remote syslog output: when to connect, what to send and what happens after a
 * failure. Portable, so that it is tested on the Host with a clock and a network that the test
 * sets.
 *
 * The core belongs to the sending thread, which calls crux_syslog_core_step() again and again, and
 * waits in between for as long as it says or until a new message comes.
 *
 * A message is numbered when it leaves the queue. The queue keeps the place where messages were
 * dropped, and their numbers are left out there. For messages dropped from the full queue, the
 * server sees a gap of the exact size. For messages dropped in Zephyr's log buffer, the gap is an
 * upper bound: Zephyr also counts messages that this output would not have sent.
 *
 * TLS gives no receipt. The message whose sending failed is kept and sent first by the next
 * connection, with the same number: the server can tell a second copy, but not a lost message. */
#ifndef CRUX_SYSLOG_CORE_H
#define CRUX_SYSLOG_CORE_H

#include "syslog_format.h"

#include <crux/syslog.h>

/* The time between two attempts to connect: this long, then twice as long each time, */
#define CRUX_SYSLOG_RETRY_MIN_MS 5000u
/* at most this long, each with a variation of 20 %, so that many devices do not come back together.
 */
#define CRUX_SYSLOG_RETRY_MAX_MS 300000u
/* A connection that lasted this long starts again at the shortest time. */
#define CRUX_SYSLOG_STABLE_MS 60000u
/* How often to look for the clock that authorities need. */
#define CRUX_SYSLOG_CLOCK_MS 5000u
/* The step has nothing to wait for but a new message or a start. */
#define CRUX_SYSLOG_WAIT_FOREVER UINT32_MAX

/* A copy of a configuration that was checked. */
typedef struct {
    crux_syslog_certificate_t authorities[CRUX_SYSLOG_TRUST_MAX];
    size_t authority_count;
    size_t fingerprint_count;
    crux_syslog_fingerprint_t fingerprints[CRUX_SYSLOG_TRUST_MAX];
    char server_name[CRUX_SYSLOG_SERVER_NAME_MAX + 1]; /* Empty for none. */
    uint16_t port;
    uint8_t address[4];
} crux_syslog_target_t;

/* False, with the target unchanged, when the configuration is not valid. */
bool crux_syslog_target_set(crux_syslog_target_t *target, const crux_syslog_config_t *config);

typedef struct {
    int64_t wall_ms;
    bool synchronized;
} crux_syslog_wall_t;

typedef struct {
    uint64_t (*up_ms)(void);
    /* False while the clock is not set. */
    bool (*wall)(crux_syslog_wall_t *wall);
    crux_syslog_to_utc_t to_utc;
    uint32_t (*random)(void);
    /* crux_log_queue_get_record() under the caller's lock. */
    bool (*take)(crux_log_record_t *record, char *text, size_t capacity, size_t *length);
    /* True for good after a panic: no network call begins then. */
    bool (*halted)(void);
    /* The three functions of syslog_transport.h. */
    crux_syslog_error_t (*open)(const crux_syslog_target_t *target, uint8_t host[4]);
    crux_syslog_error_t (*send)(const void *data, size_t length);
    void (*close)(void);
} crux_syslog_ports_t;

typedef struct {
    const crux_syslog_ports_t *ports;
    crux_syslog_target_t target;
    crux_syslog_state_t state;
    crux_syslog_error_t error;
    uint32_t sent;
    uint32_t sequence;     /* Of the last message, or 0. */
    uint32_t retry_ms;     /* The last wait without its variation, 0 for none. */
    uint64_t next_ms;      /* When the next attempt to connect starts. */
    uint64_t connected_ms; /* When the connection was made. */
    size_t frame_length;   /* Of the frame that is not sent, or 0. */
    bool frame_is_message; /* Not a notice of dropped messages. */
    uint8_t host[4];       /* The device's address on this connection, 0.0.0.0 if not known. */
    char text[CRUX_LOG_QUEUE_ENTRY_MAX];
    char frame[CRUX_SYSLOG_FRAME_MAX];
} crux_syslog_core_t;

/* Zero the core before the first call. The target must be checked. */
void crux_syslog_core_start(crux_syslog_core_t *core, const crux_syslog_ports_t *ports,
                            const crux_syslog_target_t *target);
void crux_syslog_core_stop(crux_syslog_core_t *core);
/* Makes one attempt to connect or sends one message, if there is one to make or send now. Returns
 * the longest time to wait before the next call. */
uint32_t crux_syslog_core_step(crux_syslog_core_t *core);

#endif
