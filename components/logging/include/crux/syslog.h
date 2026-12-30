/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file
 * @brief Log messages sent to a remote syslog server over TLS.
 *
 * Status: Experimental (ADR-0001 decision 4). A change is listed in the release notes.
 *
 * The syslog output is one more output of the image's log, next to the console or UART and the
 * file log. It takes the messages of Crux Logging, of Zephyr's LOG macros and, where the image logs
 * printk, of printk. They wait in a queue in RAM from the start of the system, and a thread of its
 * own sends them in the format of RFC 5424 over one TLS connection, framed as RFC 5425 says.
 * Logging never waits for the network. Nothing is sent before crux_syslog_start().
 *
 * It does not conform to RFC 5425 and RFC 9662: it sends no client certificate, knows no SHA-1
 * fingerprints and does not offer the old cipher suite TLS_RSA_WITH_AES_128_CBC_SHA. Messages can
 * be lost, because syslog has no receipt. See docs/logging-contract.md.
 *
 * Every function is for thread context, and may be called from any thread but the log thread.
 */
#ifndef CRUX_SYSLOG_H
#define CRUX_SYSLOG_H

#include <crux/logging.h>
#include <crux/status.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    CRUX_SYSLOG_DEFAULT_PORT = 6514,    /**< RFC 5425 section 4.1. */
    CRUX_SYSLOG_FINGERPRINT_BYTES = 32, /**< Of a SHA-256 hash. */
    CRUX_SYSLOG_TRUST_MAX = 2,          /**< The current value and the next one. */
    CRUX_SYSLOG_SERVER_NAME_MAX = 127   /**< Bytes, without the terminator. */
};

/** The SHA-256 hash of a server's whole certificate in DER form. */
typedef struct {
    uint8_t bytes[CRUX_SYSLOG_FINGERPRINT_BYTES];
} crux_syslog_fingerprint_t;

/** The certificate of a certification authority, in DER form. */
typedef struct {
    const uint8_t *der;
    size_t length;
} crux_syslog_certificate_t;

/**
 * The server, and how the device knows it. Give either fingerprints or authorities, not both and
 * not none: there is no connection without a check of the server.
 */
typedef struct {
    uint8_t address[4]; /**< IPv4, in the order in which it is written. */
    uint16_t port;      /**< Such as CRUX_SYSLOG_DEFAULT_PORT. */

    /** The name in the server's certificate. Required with authorities, and checked then. It is
     * also sent to the server (Server Name Indication). NULL for none.
     *
     * With authorities it must be a full DNS name, such as syslog.example.com. An IP address or a
     * name without a dot is not refused by crux_syslog_start(), but each attempt to connect fails
     * with CRUX_SYSLOG_ERROR_TLS. In the certificate, a wildcard can stand for the first label:
     * *.example.com. */
    const char *server_name;

    /** A server with one of these certificates is accepted, whatever name, dates or issuer the
     * certificate has. Its key must be, as with authorities, an RSA key of at least 2048 bits or
     * an ECDSA key, of a size or on a curve that the image's TLS library has. A certificate whose
     * key is marked for RSA-PSS only is refused. */
    const crux_syslog_fingerprint_t *fingerprints;
    size_t fingerprint_count; /**< At most CRUX_SYSLOG_TRUST_MAX. */

    /** A server is accepted when its certificate leads to one of these, is valid now and has the
     * server name. It is refused when a certificate that it sends has a SHA-1 signature, unless
     * that is one of these. Needs a set clock: until then there is no connection. */
    const crux_syslog_certificate_t *authorities;
    size_t authority_count; /**< At most CRUX_SYSLOG_TRUST_MAX. */
} crux_syslog_config_t;

typedef enum {
    CRUX_SYSLOG_OFF = 0,     /**< Not started, or stopped: messages wait in the queue. Also after a
                                  fatal error, for good. */
    CRUX_SYSLOG_WAITING = 1, /**< Started, and no attempt to connect has ended yet. */
    CRUX_SYSLOG_CONNECTED = 2, /**< The last connection was made and has shown no error. Only
                                    sending shows one: with no messages, a lost server is not
                                    noticed. */
    CRUX_SYSLOG_FAILED = 3 /**< No connection. The next attempt follows after 5 seconds, and later
                                after up to 6 minutes. */
} crux_syslog_state_t;

/** Why there is no connection. */
typedef enum {
    CRUX_SYSLOG_ERROR_NONE = 0,
    CRUX_SYSLOG_ERROR_NO_CLOCK = 1,    /**< Authorities need a set clock. */
    CRUX_SYSLOG_ERROR_NETWORK = 2,     /**< The server's address and port did not answer. */
    CRUX_SYSLOG_ERROR_TLS = 3,         /**< The two sides found no common TLS version or cipher, the
                                            server asked for a client certificate, the server name
                                            is not a full DNS name, or TLS failed.
                                            Some servers only end the connection then: CLOSED. */
    CRUX_SYSLOG_ERROR_CERTIFICATE = 4, /**< The server is not the one that the configuration names,
                                            its key is not of a kind or size that the output
                                            accepts, or a certificate that it sent has a SHA-1
                                            signature that counts. Also when memory ran out while
                                            the authorities were loaded. */
    CRUX_SYSLOG_ERROR_TIMEOUT = 5,     /**< The server did not answer or read in time. */
    CRUX_SYSLOG_ERROR_CLOSED = 6,      /**< The server or the network ended the connection. */
    CRUX_SYSLOG_ERROR_RESOURCES = 7    /**< Out of memory, sockets or the device's own network
                                            transmit buffers. Data that the server does not
                                            acknowledge can hold the buffers too. */
} crux_syslog_error_t;

typedef struct {
    crux_syslog_state_t state;
    crux_syslog_error_t error; /**< Of the last attempt or connection. NONE while connected. */
    uint32_t messages_sent;    /**< Handed to the connection since the start of the system, modulo
                                    2^32. It does not say that the server has them. */
    uint32_t messages_dropped; /**< Lost before that since the start of the system, saturating.
                                    Exact for drops from this output's own queue. With drops in
                                    Zephyr's log buffer it is an upper bound, because Zephyr also
                                    counts messages that this output would not have sent. */
    uint32_t queued_bytes;     /**< Of CONFIG_CRUX_SYSLOG_QUEUE_BYTES. */
    uint32_t progress_age_ms;  /**< Since the sending thread last showed progress, saturating. It
                                  does so at least once a minute, unless a network call hangs. */
} crux_syslog_status_t;

/**
 * Start sending the waiting and all later messages to this server.
 *
 * It does not wait for the connection: see crux_syslog_get_status().
 *
 * @param config Copied, except the bytes of the authorities' certificates, which must stay as they
 * are until crux_syslog_stop() returns.
 * @retval CRUX_OK Started.
 * @retval CRUX_ERR_INVALID_ARGUMENT NULL, no address or port, no trust or two kinds of it, too many
 * entries, an empty certificate, a server name that is too long or holds a space or a control byte,
 * or authorities without a server name.
 * @retval CRUX_ERR_INVALID_STATE Already started.
 * @retval CRUX_ERR_NOT_READY After a fatal error.
 * @retval CRUX_ERR_NOT_SUPPORTED Not in thread context.
 */
crux_status_t crux_syslog_start(const crux_syslog_config_t *config);

/**
 * End the connection and stop sending. Messages that were not sent stay in the queue for a later
 * start.
 *
 * Waits for the network step that is running, which its time limits end: at most about 10 seconds.
 * Does nothing when not started.
 *
 * @retval CRUX_OK Stopped.
 * @retval CRUX_ERR_NOT_SUPPORTED Not in thread context.
 */
crux_status_t crux_syslog_stop(void);

/**
 * Set the least severe level that is sent, initially CRUX_LOG_INFO.
 *
 * As crux_log_file_set_level(), it is applied when Zephyr's log thread hands a message over, to
 * this output only.
 *
 * @retval CRUX_OK Set.
 * @retval CRUX_ERR_INVALID_ARGUMENT Not a crux_log_level_t.
 */
crux_status_t crux_syslog_set_level(crux_log_level_t maximum_level);

/**
 * Choose whether the lines of security events are sent, initially yes. They hold account names and
 * network addresses. It is applied as crux_syslog_set_level() is, so not to what already waits.
 */
void crux_syslog_set_security_events(bool enabled);

/**
 * Read the state and the counts.
 *
 * @param[out] out Assigned only on success.
 * @retval CRUX_OK Read.
 * @retval CRUX_ERR_INVALID_ARGUMENT out is NULL.
 */
crux_status_t crux_syslog_get_status(crux_syslog_status_t *out);

#ifdef __cplusplus
}
#endif

#endif
