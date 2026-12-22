/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The start and stop of the SSH server behind <crux/ssh_zephyr.h>. Crux code only: a project never
 * includes this header. It names no SSH library type, and its dependencies come in a description,
 * so that the Host tests run it on the fake provider. See docs/ssh-provider-contract.md.
 */
#ifndef CRUX_SSH_SERVER_H
#define CRUX_SSH_SERVER_H

#include "crux_ssh_access.h"
#include "crux_ssh_provider.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Buffer for a host key fingerprint, with its terminator: "SHA256:" and 43 characters. */
#define CRUX_SSH_SERVER_FINGERPRINT_SIZE 51u

/** What the server is made of. The composition fills it, and every pointer is required unless
 * stated. */
typedef struct {
    const crux_ssh_provider_t *provider;
    const crux_ssh_callbacks_t *callbacks;
    /** Every setting except the host key, which the server fills from the store. */
    crux_ssh_config_t config;
    /** The type the store generates when it holds no host key. A stored key keeps its own type. */
    crux_ssh_key_type_t host_key_type;
    /** True once Access is initialised. */
    bool (*access_ready)(void);
    /** crux_ssh_host_key_load(), or a test double. */
    crux_status_t (*host_key_load)(crux_ssh_key_type_t type, crux_ssh_host_key_t *host_key);
    /** Writes the public fingerprint of a host key in the provider's form. */
    crux_status_t (*fingerprint)(crux_ssh_key_type_t type, const uint8_t *host_key,
                                 size_t host_key_length, char *text, size_t size);
    /** crux_ssh_cli_set_provider(), or NULL in an image with no command line over SSH. */
    crux_status_t (*cli_set_provider)(const crux_ssh_provider_t *provider);
} crux_ssh_server_t;

/**
 * Checks that Access is ready, loads the host key, notes its fingerprint, names the provider to the
 * command line and starts the provider. The loaded copy of the host key is wiped once start()
 * returns, whatever it returned: the provider holds its own copy (docs/ssh-provider-contract.md).
 *
 * @retval CRUX_OK Serving.
 * @retval CRUX_ERR_INVALID_ARGUMENT The description or a required member is NULL.
 * @retval CRUX_ERR_NOT_READY Access is not initialised. Nothing was loaded or started.
 * @retval CRUX_ERR_NO_DATA The store gave no host key. No other key is made in its place.
 * @retval CRUX_ERR_INVALID_STATE Already started. The running server is unchanged.
 * @retval CRUX_ERR_BUSY Another start, stop or fingerprint read is running.
 * @retval CRUX_ERR_IO The fingerprint, the command line or the provider failed. Nothing runs.
 */
crux_status_t crux_ssh_server_start(const crux_ssh_server_t *server);

/**
 * Stops the provider: every connection ends, and each session is logged out, before it returns.
 *
 * @retval CRUX_OK Stopped. It can be started again.
 * @retval CRUX_ERR_INVALID_STATE Not started, or called from an SSH session, which the provider
 * refuses. A running server keeps running.
 * @retval CRUX_ERR_BUSY Another start, stop or fingerprint read is running.
 */
crux_status_t crux_ssh_server_stop(void);

/**
 * Copies the fingerprint of the host key the running server offers.
 *
 * @retval CRUX_OK Copied, and terminated.
 * @retval CRUX_ERR_INVALID_ARGUMENT text is NULL or size is below
 * CRUX_SSH_SERVER_FINGERPRINT_SIZE.
 * @retval CRUX_ERR_INVALID_STATE Not started.
 * @retval CRUX_ERR_BUSY Another start, stop or fingerprint read is running.
 */
crux_status_t crux_ssh_server_fingerprint(char *text, size_t size);

#ifdef CRUX_SSH_SERVER_TESTING
/** Test seam: the buffer that a start loads the host key into. */
const crux_ssh_host_key_t *crux_ssh_server_test_held_key(void);
#endif

#ifdef __cplusplus
}
#endif

#endif /* CRUX_SSH_SERVER_H */
