/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The start and stop of the SSH server. See crux_ssh_server.h.
 *
 * One atomic state orders start, stop and the fingerprint read with no lock: each moves the state
 * from the value it needs to CHANGING, and a call that finds CHANGING returns CRUX_ERR_BUSY. The
 * provider has its own lock, and its callbacks never read this state.
 */
#include "crux_ssh_server.h"

#include <stdatomic.h>
#include <string.h>

enum { SERVER_STOPPED = 0, SERVER_CHANGING = 1, SERVER_STARTED = 2 };

static atomic_int state = SERVER_STOPPED;
/* Written only while this file holds CHANGING. */
static const crux_ssh_provider_t *running_provider;
static char fingerprint[CRUX_SSH_SERVER_FINGERPRINT_SIZE];
/* The host key from the store, held only while the provider's start() runs. */
static crux_ssh_host_key_t held_key;

/*
 * Volatile stores, so that the compiler keeps them although nothing reads the buffer afterwards
 * (SEI CERT C MSC06-C, compliant solution for C99). C23 memset_explicit() is the standard call, and
 * this code is C17.
 */
static void wipe(void *buffer, size_t length)
{
    volatile uint8_t *bytes = buffer;

    for (size_t i = 0; i < length; ++i) {
        bytes[i] = 0u;
    }
}

/* Moves the state from `from` to CHANGING. On failure, *refusal says why: another call is changing
 * it, or the server is not in the state the call needs. */
static bool take(int from, crux_status_t *refusal)
{
    int found = from;

    if (atomic_compare_exchange_strong(&state, &found, SERVER_CHANGING)) {
        return true;
    }
    *refusal = found == SERVER_CHANGING ? CRUX_ERR_BUSY : CRUX_ERR_INVALID_STATE;
    return false;
}

static bool complete(const crux_ssh_server_t *server)
{
    return server != NULL && server->provider != NULL && server->provider->start != NULL &&
           server->provider->stop != NULL && server->callbacks != NULL &&
           server->access_ready != NULL && server->host_key_load != NULL &&
           server->fingerprint != NULL;
}

/* Runs with CHANGING held. The loaded key is wiped on every path out. */
static crux_status_t start_held(const crux_ssh_server_t *server)
{
    crux_ssh_config_t config = server->config;
    crux_status_t status;

    if (!server->access_ready()) {
        return CRUX_ERR_NOT_READY;
    }
    if (server->host_key_load(server->host_key_type, &held_key) != CRUX_OK) {
        /* The load has emitted ssh.host_key_missing, and the store generates no other key. */
        wipe(&held_key, sizeof(held_key));
        return CRUX_ERR_NO_DATA;
    }
    status = server->fingerprint(held_key.type, held_key.key, held_key.length, fingerprint,
                                 sizeof(fingerprint));
    if (status == CRUX_OK && server->cli_set_provider != NULL) {
        status = server->cli_set_provider(server->provider);
    }
    if (status == CRUX_OK) {
        config.host_key_type = held_key.type;
        config.host_key = held_key.key;
        config.host_key_length = held_key.length;
        status = server->provider->start(&config, server->callbacks);
    }
    /* The provider has made its own copy, or has failed: either way this one is no longer used. */
    wipe(&held_key, sizeof(held_key));
    return status == CRUX_OK ? CRUX_OK : CRUX_ERR_IO;
}

crux_status_t crux_ssh_server_start(const crux_ssh_server_t *server)
{
    crux_status_t status;

    if (!complete(server)) {
        return CRUX_ERR_INVALID_ARGUMENT;
    }
    if (!take(SERVER_STOPPED, &status)) {
        return status;
    }
    status = start_held(server);
    if (status == CRUX_OK) {
        running_provider = server->provider;
        atomic_store(&state, SERVER_STARTED);
    } else {
        memset(fingerprint, 0, sizeof(fingerprint));
        atomic_store(&state, SERVER_STOPPED);
    }
    return status;
}

crux_status_t crux_ssh_server_stop(void)
{
    crux_status_t status;

    if (!take(SERVER_STARTED, &status)) {
        return status;
    }
    /* It ends every connection, and returns after each connection_closed has returned. */
    status = running_provider->stop();
    if (status != CRUX_OK) {
        /* Called from one of its callbacks: the server keeps running. */
        atomic_store(&state, SERVER_STARTED);
        return CRUX_ERR_INVALID_STATE;
    }
    running_provider = NULL;
    memset(fingerprint, 0, sizeof(fingerprint));
    atomic_store(&state, SERVER_STOPPED);
    return CRUX_OK;
}

crux_status_t crux_ssh_server_fingerprint(char *text, size_t size)
{
    crux_status_t status;

    if (text == NULL || size < CRUX_SSH_SERVER_FINGERPRINT_SIZE) {
        return CRUX_ERR_INVALID_ARGUMENT;
    }
    if (!take(SERVER_STARTED, &status)) {
        return status;
    }
    memcpy(text, fingerprint, sizeof(fingerprint));
    text[CRUX_SSH_SERVER_FINGERPRINT_SIZE - 1u] = '\0';
    atomic_store(&state, SERVER_STARTED);
    return CRUX_OK;
}

#ifdef CRUX_SSH_SERVER_TESTING
const crux_ssh_host_key_t *crux_ssh_server_test_held_key(void)
{
    return &held_key;
}
#endif
