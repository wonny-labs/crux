/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The start and stop of the SSH server on Zephyr (<crux/ssh_zephyr.h>, Experimental): the wolfSSH
 * provider, the shared callback table, the host key from the credential store and the settings of
 * the CONFIG_CRUX_SSH_* symbols, handed to crux_ssh_server.c. It includes no Zephyr header: the
 * build gives it the Kconfig values.
 */
#include "crux_ssh_access.h"
#include "crux_ssh_callbacks.h"
#include "crux_ssh_server.h"
#include "crux_ssh_wolf_provider.h"
#ifdef CONFIG_CRUX_SSH_CLI
#include "crux_ssh_cli.h"
#endif

#include <crux/ssh_zephyr.h>

_Static_assert(CRUX_SSH_FINGERPRINT_SIZE == CRUX_SSH_SERVER_FINGERPRINT_SIZE,
               "the public buffer holds the server's fingerprint");
_Static_assert(CRUX_SSH_FINGERPRINT_SIZE == CRUX_SSH_WOLF_FINGERPRINT_SIZE,
               "the server's fingerprint is the provider's");

crux_status_t crux_ssh_start(void)
{
    const crux_ssh_server_t server = {
        .provider = crux_ssh_wolf_provider(),
        .callbacks = crux_ssh_callback_table(),
        .config =
            {
                .port = CONFIG_CRUX_SSH_PORT,
                .max_connections = CONFIG_CRUX_SSH_MAX_CONNECTIONS,
                .max_auth_attempts = CONFIG_CRUX_SSH_MAX_AUTH_ATTEMPTS,
                .auth_timeout_ms = CONFIG_CRUX_SSH_AUTH_TIMEOUT_MS,
                .io_timeout_ms = CONFIG_CRUX_SSH_IO_TIMEOUT_MS,
                /* Empty is every address, and the provider refuses an empty text, so an empty
                 * setting is NULL. */
                .bind_address =
                    sizeof(CONFIG_CRUX_SSH_BIND_ADDRESS) > 1u ? CONFIG_CRUX_SSH_BIND_ADDRESS : NULL,
            },
        /* What the credential store of this image's crypto profile can generate
         * (wolf_ssh_settings.cmake). */
        .host_key_type = CRUX_SSH_START_HOST_KEY_TYPE,
        .access_ready = crux_ssh_access_ready,
        .host_key_load = crux_ssh_host_key_load,
        .fingerprint = crux_ssh_wolf_host_key_fingerprint,
#ifdef CONFIG_CRUX_SSH_CLI
        .cli_set_provider = crux_ssh_cli_set_provider,
#else
        .cli_set_provider = NULL,
#endif
    };

    return crux_ssh_server_start(&server);
}

crux_status_t crux_ssh_stop(void)
{
    return crux_ssh_server_stop();
}

crux_status_t crux_ssh_host_key_fingerprint(char *text, size_t size)
{
    return crux_ssh_server_fingerprint(text, size);
}
