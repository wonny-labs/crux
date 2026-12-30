/* SPDX-License-Identifier: Apache-2.0 */
/* The decisions of syslog_core.h. */
#include "syslog_core.h"

#include <stdio.h>
#include <string.h>

#define OWN_SOURCE "crux_syslog"

/* The configuration. */

/* Copies the name. False when it cannot be the name of a server. */
static bool copy_name(char out[CRUX_SYSLOG_SERVER_NAME_MAX + 1], const char *name)
{
    size_t length = 0;
    for (; name != NULL && name[length] != '\0'; ++length) {
        unsigned char byte = (unsigned char)name[length];
        if (length == CRUX_SYSLOG_SERVER_NAME_MAX || byte <= 0x20u || byte >= 0x7Fu) {
            return false;
        }
        out[length] = name[length];
    }
    out[length] = '\0';
    return true;
}

static bool copy_trust(crux_syslog_target_t *target, const crux_syslog_config_t *config)
{
    size_t pins = config->fingerprint_count;
    size_t authorities = config->authority_count;
    if (pins > CRUX_SYSLOG_TRUST_MAX || authorities > CRUX_SYSLOG_TRUST_MAX ||
        (pins > 0u) == (authorities > 0u)) {
        return false;
    }
    if (pins > 0u) {
        if (config->fingerprints == NULL) {
            return false;
        }
        memcpy(target->fingerprints, config->fingerprints, pins * sizeof(*config->fingerprints));
        target->fingerprint_count = pins;
        return true;
    }
    if (config->authorities == NULL || target->server_name[0] == '\0') {
        return false;
    }
    for (size_t index = 0; index < authorities; ++index) {
        if (config->authorities[index].der == NULL || config->authorities[index].length == 0u) {
            return false;
        }
        target->authorities[index] = config->authorities[index];
    }
    target->authority_count = authorities;
    return true;
}

bool crux_syslog_target_set(crux_syslog_target_t *target, const crux_syslog_config_t *config)
{
    static const uint8_t no_address[4] = {0};
    crux_syslog_target_t checked;
    memset(&checked, 0, sizeof(checked));
    if (config == NULL || config->port == 0u ||
        memcmp(config->address, no_address, sizeof(no_address)) == 0 ||
        !copy_name(checked.server_name, config->server_name) || !copy_trust(&checked, config)) {
        return false;
    }
    memcpy(checked.address, config->address, sizeof(checked.address));
    checked.port = config->port;
    *target = checked;
    return true;
}

/* The connection. */

static uint32_t halt(crux_syslog_core_t *core)
{
    core->state = CRUX_SYSLOG_OFF;
    core->error = CRUX_SYSLOG_ERROR_NONE;
    return CRUX_SYSLOG_WAIT_FOREVER;
}

static uint32_t wait_until_next(const crux_syslog_core_t *core, uint64_t now)
{
    return (uint32_t)(core->next_ms - now); /* At most the longest wait and its variation. */
}

static uint32_t fail(crux_syslog_core_t *core, crux_syslog_error_t error)
{
    uint64_t now = core->ports->up_ms();
    if (core->state == CRUX_SYSLOG_CONNECTED && now - core->connected_ms >= CRUX_SYSLOG_STABLE_MS) {
        core->retry_ms = 0u;
    }
    if (core->retry_ms == 0u) {
        core->retry_ms = CRUX_SYSLOG_RETRY_MIN_MS;
    } else if (core->retry_ms > CRUX_SYSLOG_RETRY_MAX_MS / 2u) {
        core->retry_ms = CRUX_SYSLOG_RETRY_MAX_MS;
    } else {
        core->retry_ms *= 2u;
    }
    uint32_t percent = 80u + (core->ports->random() % 41u);
    core->next_ms = now + ((uint64_t)(core->retry_ms / 100u) * percent);
    core->state = CRUX_SYSLOG_FAILED;
    core->error = error;
    return wait_until_next(core, now);
}

static uint32_t open_connection(crux_syslog_core_t *core)
{
    crux_syslog_wall_t wall;
    uint64_t now = core->ports->up_ms();
    if (now < core->next_ms) {
        return wait_until_next(core, now);
    }
    if (core->target.authority_count > 0u && !core->ports->wall(&wall)) {
        core->state = CRUX_SYSLOG_WAITING;
        core->error = CRUX_SYSLOG_ERROR_NO_CLOCK;
        core->next_ms = now + CRUX_SYSLOG_CLOCK_MS;
        return CRUX_SYSLOG_CLOCK_MS;
    }
    memset(core->host, 0, sizeof(core->host));
    crux_syslog_error_t error = core->ports->open(&core->target, core->host);
    if (core->ports->halted()) {
        return halt(core);
    }
    if (error != CRUX_SYSLOG_ERROR_NONE) {
        return fail(core, error);
    }
    core->state = CRUX_SYSLOG_CONNECTED;
    core->error = CRUX_SYSLOG_ERROR_NONE;
    core->connected_ms = core->ports->up_ms();
    return 0u;
}

/* The messages. */

/* Counts this many messages, and returns the number of the last one. */
static uint32_t count_on(crux_syslog_core_t *core, uint32_t messages)
{
    uint64_t passed = (uint64_t)core->sequence + messages;
    core->sequence = (uint32_t)((passed - 1u) % CRUX_SYSLOG_SEQUENCE_MAX) + 1u;
    return core->sequence;
}

/* Takes the next message out of the queue into the frame. False when there is none. */
static bool next_frame(crux_syslog_core_t *core)
{
    static const uint8_t no_host[4] = {0};
    crux_log_record_t record;
    size_t length = 0;
    crux_syslog_wall_t wall;
    if (core->frame_length > 0u) {
        return true;
    }
    if (!core->ports->take(&record, core->text, sizeof(core->text), &length)) {
        return false;
    }
    uint64_t now = core->ports->up_ms();
    crux_syslog_message_t message = {.up_ms = record.up_ms,
                                     .source = record.source,
                                     .text = core->text,
                                     .length = length,
                                     .level = record.level};
    core->frame_is_message = record.dropped == 0u;
    if (core->frame_is_message) {
        message.sequence = count_on(core, 1u);
    } else {
        (void)count_on(core, record.dropped);
        int written = snprintf(core->text, sizeof(core->text), "--- %lu log messages dropped ---",
                               (unsigned long)record.dropped);
        message.up_ms = now;
        message.source = OWN_SOURCE;
        message.level = (uint8_t)CRUX_LOG_WARN;
        message.length = written > 0 ? (size_t)written : 0u;
    }
    if (memcmp(core->host, no_host, sizeof(no_host)) != 0) {
        message.host = core->host;
    }
    if (core->ports->wall(&wall)) {
        message.wall_set = true;
        message.synchronized = wall.synchronized;
        message.wall_ms = wall.wall_ms - (int64_t)(now - message.up_ms);
    }
    core->frame_length =
        crux_syslog_format(&message, core->ports->to_utc, core->frame, sizeof(core->frame));
    return true;
}

static uint32_t send_next(crux_syslog_core_t *core)
{
    if (!next_frame(core)) {
        return CRUX_SYSLOG_WAIT_FOREVER;
    }
    crux_syslog_error_t error = core->ports->send(core->frame, core->frame_length);
    if (core->ports->halted()) {
        return halt(core);
    }
    if (error != CRUX_SYSLOG_ERROR_NONE) {
        core->ports->close();
        return fail(core, error);
    }
    core->frame_length = 0u;
    core->sent += core->frame_is_message ? 1u : 0u;
    return 0u;
}

/* The core. */

void crux_syslog_core_start(crux_syslog_core_t *core, const crux_syslog_ports_t *ports,
                            const crux_syslog_target_t *target)
{
    core->ports = ports;
    core->target = *target;
    core->state = CRUX_SYSLOG_WAITING;
    core->error = CRUX_SYSLOG_ERROR_NONE;
    core->retry_ms = 0u;
    core->next_ms = 0u;
}

void crux_syslog_core_stop(crux_syslog_core_t *core)
{
    if (core->state == CRUX_SYSLOG_CONNECTED && !core->ports->halted()) {
        core->ports->close();
    }
    core->state = CRUX_SYSLOG_OFF;
    core->error = CRUX_SYSLOG_ERROR_NONE;
}

uint32_t crux_syslog_core_step(crux_syslog_core_t *core)
{
    if (core->state == CRUX_SYSLOG_OFF) {
        return CRUX_SYSLOG_WAIT_FOREVER;
    }
    if (core->ports->halted()) {
        return halt(core);
    }
    return core->state == CRUX_SYSLOG_CONNECTED ? send_next(core) : open_connection(core);
}
