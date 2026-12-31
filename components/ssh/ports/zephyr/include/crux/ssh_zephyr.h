/* SPDX-License-Identifier: Apache-2.0 */
#ifndef CRUX_SSH_ZEPHYR_H
#define CRUX_SSH_ZEPHYR_H

/**
 * @file
 * @brief Start and stop of the SSH server, with the command line and SFTP, on Zephyr. A
 * composition interface.
 *
 * Status: Experimental (ADR-0001 decision 4). A change is listed in the release notes.
 *
 * This is a composition interface, not a portable one (ADR-0033, rules of
 * docs/composition-interfaces.md). It binds the Crux SSH entry points to the wolfSSH provider and
 * to the Zephyr sockets, so only the platform composition of a product calls it, and a native-free
 * consumer check rejects the target that publishes it (crux::ssh_zephyr). The header includes no
 * Zephyr, wolfSSL, wolfSSH, vendor, adapter or private header, and names no SSH library type.
 *
 * A product reaches it by linking the CMake target crux::ssh_zephyr, which adds this include root
 * and crux::base. CONFIG_CRUX_SSH builds the server, on the Wolf profile or, Experimental, on Mbed
 * TLS with wolfCrypt for SSH (ADR-0034). Every setting is a Kconfig symbol: the port, the listen
 * address, the connection and attempt limits, the time limits (CONFIG_CRUX_SSH_*), and
 * CONFIG_CRUX_SSH_CLI and CONFIG_CRUX_SSH_SFTP, which select the command line over SSH and SFTP.
 * The host key is the device's, from the credential store. On the first start the store generates a
 * key: Ed25519 on the Wolf profile and ECDSA P-256 beside Mbed TLS, whose PSA core has no Ed25519.
 * A stored key keeps its type on either.
 *
 * Order, for a product's start code: the credential store has started, crux_access_init() has
 * returned, and, with CONFIG_CRUX_SSH_CLI, the command tables have been passed to crux_cli_init()
 * and the services that the commands and SFTP call have started. The listen address, when
 * CONFIG_CRUX_SSH_BIND_ADDRESS sets one, is on an interface. Then crux_ssh_start(), from thread
 * context. Call start, stop and the fingerprint read from one thread at a time: a call that meets
 * another returns CRUX_ERR_BUSY.
 *
 * The private key. The start copies the host key from the store into one buffer, hands it to the
 * provider, which keeps its own copy, and wipes the buffer before it returns, whatever the result.
 * The provider wipes its copy at stop. Nothing prints or returns the private key.
 *
 * The first start, when the store holds no host key yet, generates the key and saves the store on
 * the calling thread. The key generation, the sealing and the file writes run on the caller's
 * stack, which also holds short-lived copies of the key that are wiped before they go out of
 * scope. The stack that this takes is not measured on a target.
 *
 * A later start reads the key, and can still make a file write on the calling thread: the store
 * keeps the key in two slots, and when the other slot lacks it or is damaged, the store copies
 * the active slot over it first, without generating or sealing anything. If that repair fails,
 * the start returns CRUX_ERR_NO_DATA although the key exists.
 */

#include <crux/status.h>

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Buffer for crux_ssh_host_key_fingerprint(), with its terminator. */
#define CRUX_SSH_FINGERPRINT_SIZE 51u

/**
 * Start the SSH server and return. Its listener and one worker per connection run on threads of
 * their own, with the stacks and priorities of the CONFIG_CRUX_SSH_* symbols.
 *
 * @retval CRUX_OK Serving.
 * @retval CRUX_ERR_NOT_READY Access is not initialised. Nothing was read or started.
 * @retval CRUX_ERR_NO_DATA The credential store gave no host key: it is not ready, or could not
 * generate, save, repair or read the key. No other key is made in its place, and nothing was
 * started. The start emits the security event ssh.host_key_missing through
 * crux_security_event_emit(), which can drop it, for example when the event ring is full or not
 * initialised (docs/security-event-contract.md).
 * @retval CRUX_ERR_INVALID_STATE Already started. The running server and its sessions are
 * unchanged.
 * @retval CRUX_ERR_BUSY Another start, stop or fingerprint read is running.
 * @retval CRUX_ERR_IO The server could not start, for example because the port is in use or the
 * listen address is on no interface. Nothing runs.
 */
crux_status_t crux_ssh_start(void);

/**
 * Stop the SSH server. Every connection ends, and each session is logged out of Access, before it
 * returns. Thread context, and never from an SSH session. It waits, without a time limit, for the
 * call that each session is in.
 *
 * @retval CRUX_OK Stopped. crux_ssh_start() can start it again, and loads the host key again.
 * @retval CRUX_ERR_INVALID_STATE Not started, or called from an SSH session. A running server
 * keeps running.
 * @retval CRUX_ERR_BUSY Another start, stop or fingerprint read is running.
 */
crux_status_t crux_ssh_stop(void);

/**
 * Copy the fingerprint of the host key that the running server offers, as OpenSSH prints it:
 * "SHA256:" and 43 characters of Base64 with no padding. It is public: a person compares it with
 * what an SSH client shows at the first connection.
 *
 * @param[out] text Receives the terminated fingerprint.
 * @param size Size of text, at least CRUX_SSH_FINGERPRINT_SIZE.
 * @retval CRUX_OK Copied.
 * @retval CRUX_ERR_INVALID_ARGUMENT text is NULL or size is too small.
 * @retval CRUX_ERR_INVALID_STATE Not started.
 * @retval CRUX_ERR_BUSY Another start, stop or fingerprint read is running.
 */
crux_status_t crux_ssh_host_key_fingerprint(char *text, size_t size);

#ifdef __cplusplus
}
#endif

#endif /* CRUX_SSH_ZEPHYR_H */
