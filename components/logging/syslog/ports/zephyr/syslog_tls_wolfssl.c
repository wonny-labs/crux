/* SPDX-License-Identifier: Apache-2.0 */
/* The connection of syslog_transport.h: wolfSSL over a plain Zephyr TCP socket, because the module
 * has no TLS sockets for this Zephyr release. This is the only file of the output that includes a
 * wolfSSL header.
 *
 * Trust. wolfSSL checks the server's certificate and its chain, and calls check_certificate(). With
 * authorities, wolfSSL's result stands, except that a SHA-1 signature is refused. With
 * fingerprints, the hash of the server's own certificate decides, and the errors that wolfSSL finds
 * in the chain are accepted. The handshake itself proves that the server has the certificate's key.
 * A certificate whose error was accepted must not become an authority for a later connection, so
 * each connection has a context of its own.
 * That also keeps clear of CVE-2026-150192, which needs a session object that is used again. */
#include "syslog_transport.h"

#include <crux/time.h>

#include <errno.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/net/socket.h>
#include <zephyr/sys/util.h>

#include <wolfssl/error-ssl.h>
#include <wolfssl/ssl.h>
#include <wolfssl/wolfcrypt/asn.h>
#include <wolfssl/wolfcrypt/asn_public.h>
#include <wolfssl/wolfcrypt/error-crypt.h>
#include <wolfssl/wolfcrypt/hash.h>
#include <wolfssl/wolfcrypt/sha256.h>

#if !defined(WOLFSSL_ALWAYS_VERIFY_CB) || !defined(HAVE_SNI)
#error "the syslog output needs WOLFSSL_ALWAYS_VERIFY_CB and HAVE_SNI"
#endif

/* The longest time for each function of syslog_transport.h. */
#define OPEN_MS 10000
#define SEND_MS 5000
#define CLOSE_MS 1000

/* Between two attempts to get a transmit buffer. Zephyr's own blocking send starts with it too. */
#define BUFFER_RETRY_MS 10

/* RFC 9325 section 4.5. wolfSSL's own minimum is 1024. */
#define RSA_BITS_MIN 2048

/* TLS 1.3 first, then the four suites of RFC 9325 section 4.2 for TLS 1.2. The first of them is the
 * one that RFC 9662 section 4 asks for. wolfSSL leaves out what the image does not have. */
#define CIPHERS                                                                                    \
    "TLS13-AES128-GCM-SHA256:TLS13-AES256-GCM-SHA384:"                                             \
    "ECDHE-RSA-AES128-GCM-SHA256:ECDHE-ECDSA-AES128-GCM-SHA256:"                                   \
    "ECDHE-RSA-AES256-GCM-SHA384:ECDHE-ECDSA-AES256-GCM-SHA384"

BUILD_ASSERT(CRUX_SYSLOG_FINGERPRINT_BYTES == WC_SHA256_DIGEST_SIZE, "a fingerprint is a SHA-256");

static struct {
    const crux_syslog_target_t *target;
    WOLFSSL_CTX *context;
    WOLFSSL *session;
    int64_t deadline_ms;
    int socket;
    bool waits;     /* The callbacks may wait until the deadline. */
    bool timed_out; /* These five are of the connection and stay once set. */
    bool starved;   /* No transmit buffer became free until the deadline. */
    bool ended;     /* By the server or the network. */
    bool refused;   /* The certificate. */
    bool accepted;  /* The certificate. */
} connection = {.socket = -1};

/* The socket. */

/* Waits for the socket until the deadline. */
static bool wait_for(short events)
{
    int64_t left_ms = connection.deadline_ms - k_uptime_get();
    struct zsock_pollfd entry = {.fd = connection.socket, .events = events};
    int ready = left_ms > 0 ? zsock_poll(&entry, 1, (int)left_ms) : 0;
    if (ready == 0) {
        connection.timed_out = true;
    } else if (ready < 0) {
        connection.ended = true;
    }
    return ready > 0;
}

static bool is_blocked(void)
{
    return errno == EAGAIN || errno == EWOULDBLOCK;
}

/* Zephyr's TCP stack has no free transmit buffer. Other socket providers can say ENOMEM. */
static bool is_out_of_buffers(void)
{
    return errno == ENOBUFS || errno == ENOMEM;
}

/* Gives the stack time to free a buffer. zsock_poll() does not tell when one is free: it would
 * return at once. */
static bool wait_for_buffer(void)
{
    if (k_uptime_get() >= connection.deadline_ms) {
        connection.starved = true;
        return false;
    }
    (void)k_msleep(BUFFER_RETRY_MS);
    return true;
}

static int receive(WOLFSSL *session, char *data, int length, void *unused)
{
    ARG_UNUSED(session);
    ARG_UNUSED(unused);
    for (;;) {
        /* wolfSSL reads on by itself, so data without end must not get past the deadline. */
        if (k_uptime_get() >= connection.deadline_ms) {
            connection.timed_out = true;
            return WOLFSSL_CBIO_ERR_GENERAL;
        }
        ssize_t got = zsock_recv(connection.socket, data, (size_t)length, ZSOCK_MSG_DONTWAIT);
        if (got > 0) {
            return (int)got;
        }
        if (got == 0 || !is_blocked()) {
            connection.ended = true;
            return got == 0 ? WOLFSSL_CBIO_ERR_CONN_CLOSE : WOLFSSL_CBIO_ERR_CONN_RST;
        }
        if (!connection.waits) {
            return WOLFSSL_CBIO_ERR_WANT_READ;
        }
        if (!wait_for(ZSOCK_POLLIN)) {
            return WOLFSSL_CBIO_ERR_GENERAL;
        }
    }
}

static int transmit(WOLFSSL *session, char *data, int length, void *unused)
{
    ARG_UNUSED(session);
    ARG_UNUSED(unused);
    for (;;) {
        ssize_t put = zsock_send(connection.socket, data, (size_t)length, ZSOCK_MSG_DONTWAIT);
        if (put > 0) {
            return (int)put;
        }
        bool no_buffer = put < 0 && is_out_of_buffers();
        if (put < 0 && !no_buffer && !is_blocked()) {
            connection.ended = true;
            return WOLFSSL_CBIO_ERR_CONN_RST;
        }
        if (!(no_buffer ? wait_for_buffer() : wait_for(ZSOCK_POLLOUT))) {
            return WOLFSSL_CBIO_ERR_GENERAL;
        }
    }
}

static crux_syslog_error_t connect_socket(const crux_syslog_target_t *target, uint8_t host[4])
{
    struct sockaddr_in server = {.sin_family = AF_INET, .sin_port = htons(target->port)};
    struct sockaddr_in own;
    socklen_t own_length = sizeof(own);
    memcpy(&server.sin_addr, target->address, sizeof(target->address));
    connection.socket = zsock_socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (connection.socket < 0) {
        return CRUX_SYSLOG_ERROR_RESOURCES;
    }
    int flags = zsock_fcntl(connection.socket, ZVFS_F_GETFL, 0);
    if (flags < 0 || zsock_fcntl(connection.socket, ZVFS_F_SETFL, flags | ZVFS_O_NONBLOCK) != 0) {
        return CRUX_SYSLOG_ERROR_RESOURCES;
    }
    if (zsock_connect(connection.socket, (const struct sockaddr *)&server, sizeof(server)) != 0) {
        int failure = 0;
        socklen_t length = sizeof(failure);
        if (errno != EINPROGRESS || !wait_for(ZSOCK_POLLOUT) ||
            zsock_getsockopt(connection.socket, SOL_SOCKET, SO_ERROR, &failure, &length) != 0 ||
            failure != 0) {
            return CRUX_SYSLOG_ERROR_NETWORK;
        }
    }
    if (zsock_getsockname(connection.socket, (struct sockaddr *)&own, &own_length) == 0) {
        memcpy(host, &own.sin_addr, sizeof(own.sin_addr));
    }
    return CRUX_SYSLOG_ERROR_NONE;
}

/* The server's certificate. */

static bool has_fingerprint(const WOLFSSL_BUFFER_INFO *certificate)
{
    crux_syslog_fingerprint_t found;
    if (wc_Sha256Hash(certificate->buffer, certificate->length, found.bytes) != 0) {
        return false;
    }
    for (size_t index = 0; index < connection.target->fingerprint_count; ++index) {
        if (memcmp(&found, &connection.target->fingerprints[index], sizeof(found)) == 0) {
            return true;
        }
    }
    return false;
}

#if !defined(NO_RSA)
static bool is_long_enough(const DecodedCert *decoded)
{
    const byte *modulus = NULL; /* Without leading zeros. */
    const byte *exponent = NULL;
    word32 modulus_bytes = 0;
    word32 exponent_bytes = 0;
    word32 index = 0;
    if (wc_RsaPublicKeyDecode_ex(decoded->publicKey, &index, decoded->pubKeySize, &modulus,
                                 &modulus_bytes, &exponent, &exponent_bytes) != 0) {
        return false;
    }
    return modulus_bytes > RSA_BITS_MIN / 8 ||
           (modulus_bytes == RSA_BITS_MIN / 8 && (modulus[0] & 0x80u) != 0u);
}
#endif

/* The names of the TLS 1.3 cipher suites do not say the kind of key. wolfSSL compares the size of
 * an RSA key in whole bytes, and a fingerprint makes up for the errors that wolfSSL finds. */
static bool has_good_key(const DecodedCert *decoded)
{
#if !defined(NO_RSA)
    if (decoded->keyOID == (word32)RSAk) {
        return is_long_enough(decoded);
    }
#endif
    return decoded->keyOID == (word32)ECDSAk;
}

#if defined(WC_RSA_PSS) && !defined(NO_RSA)
/* The hash of an RSA-PSS signature is in its parameters, and SHA-1 when they name none (RFC 4055
 * section 3.1). They start with SEQUENCE, [0], SEQUENCE and the OID of the hash, which has a NULL
 * behind it or nothing. Whatever is not SHA-256, SHA-384 or SHA-512 in this form is refused. */
static bool has_good_pss_hash(const DecodedCert *decoded)
{
    static const byte bare[] = {0xa0, 13, 0x30, 11};
    static const byte with_null[] = {0xa0, 15, 0x30, 13};
    static const byte sha2[] = {0x06, 9, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02};
    const byte *hash = &decoded->source[decoded->sigParamsIndex + 2u]; /* Behind the SEQUENCE. */
    if (decoded->sigParamsLength < 2u + sizeof(bare) + sizeof(sha2) + 1u || hash[-1] >= 0x80u ||
        (memcmp(hash, bare, sizeof(bare)) != 0 &&
         memcmp(hash, with_null, sizeof(with_null)) != 0) ||
        memcmp(&hash[sizeof(bare)], sha2, sizeof(sha2)) != 0) {
        return false;
    }
    byte size = hash[sizeof(bare) + sizeof(sha2)]; /* 1, 2 and 3: SHA-256, SHA-384, SHA-512. */
    return size >= 1u && size <= 3u;
}
#endif

/* RFC 9325 section 4.5: no SHA-1. wolfSSL has no setting for it, except NO_SHA for the whole image.
 * The Zephyr module of wolfSSL has no MD5. */
static bool has_good_signature(const DecodedCert *decoded)
{
#if defined(WC_RSA_PSS) && !defined(NO_RSA)
    if (decoded->signatureOID == (word32)CTC_RSASSAPSS) {
        return has_good_pss_hash(decoded);
    }
#endif
    return decoded->signatureOID != (word32)CTC_SHAwRSA &&
           decoded->signatureOID != (word32)CTC_SHAwECDSA &&
           decoded->signatureOID != (word32)CTC_SHAwDSA;
}

static bool passes(const WOLFSSL_BUFFER_INFO *certificate, bool (*is_good)(const DecodedCert *))
{
    DecodedCert decoded;
    wc_InitDecodedCert(&decoded, certificate->buffer, certificate->length, NULL);
    bool good = wc_ParseCert(&decoded, CERT_TYPE, NO_VERIFY, NULL) == 0 && is_good(&decoded);
    wc_FreeDecodedCert(&decoded);
    return good;
}

static bool is_configured(const WOLFSSL_BUFFER_INFO *certificate)
{
    for (size_t index = 0; index < connection.target->authority_count; ++index) {
        const crux_syslog_certificate_t *authority = &connection.target->authorities[index];
        if (certificate->length == authority->length &&
            memcmp(certificate->buffer, authority->der, authority->length) == 0) {
            return true;
        }
    }
    return false;
}

/* Every certificate that the server sent, because wolfSSL does not tell which of them lead to the
 * authority. Nobody relies on the signature of a configured one (RFC 8446 section 4.4.2.4). */
static bool has_good_signatures(const WOLFSSL_X509_STORE_CTX *store)
{
    for (int index = 0; index < store->totalCerts; ++index) {
        const WOLFSSL_BUFFER_INFO *certificate = &store->certs[index];
        if (!is_configured(certificate) && !passes(certificate, has_good_signature)) {
            return false;
        }
    }
    return true;
}

/* wolfSSL calls it for an authority of the chain only when that has an error, and always for the
 * server's own certificate: first with the result of the chain, then again with that of the name.
 * The result is whether to go on. */
static int check_certificate(int valid, WOLFSSL_X509_STORE_CTX *store)
{
    bool is_server = store->error_depth == 0;
    bool has_certificate = store->certs != NULL && store->totalCerts > 0;
    bool good = valid != 0;
    if (connection.target->fingerprint_count > 0u) {
        good = !is_server || (has_certificate && has_fingerprint(&store->certs[0]));
    }
    if (is_server && good) {
        good = has_certificate && passes(&store->certs[0], has_good_key) &&
               (connection.target->fingerprint_count > 0u || has_good_signatures(store));
    }
    if (!good) {
        connection.refused = true;
    } else if (is_server) {
        connection.accepted = true;
    }
    return good ? 1 : 0;
}

/* For the dates of certificates. wolfSSL would else read a clock that Crux does not set. */
static time_t now(time_t *out)
{
    crux_realtime_snapshot_t clock;
    time_t seconds = 0; /* Before every certificate. */
    if (crux_realtime_get_snapshot(&clock) == CRUX_OK && clock.is_valid) {
        seconds = (time_t)clock.timestamp.seconds;
    }
    if (out != NULL) {
        *out = seconds;
    }
    return seconds;
}

/* The connection. */

static crux_syslog_error_t failure_of(int code)
{
    if (connection.refused) {
        return CRUX_SYSLOG_ERROR_CERTIFICATE;
    }
    if (connection.timed_out) {
        return CRUX_SYSLOG_ERROR_TIMEOUT;
    }
    if (connection.starved || code == MEMORY_E) {
        return CRUX_SYSLOG_ERROR_RESOURCES;
    }
    return connection.ended ? CRUX_SYSLOG_ERROR_CLOSED : CRUX_SYSLOG_ERROR_TLS;
}

static bool set_up_context(const crux_syslog_target_t *target)
{
    WOLFSSL_CTX *context = connection.context;
    if (wolfSSL_CTX_SetMinVersion(context, WOLFSSL_TLSV1_2) != WOLFSSL_SUCCESS ||
        wolfSSL_CTX_set_cipher_list(context, CIPHERS) != WOLFSSL_SUCCESS) {
        return false;
    }
#if !defined(NO_RSA)
    /* For the authorities too, those below and those in the server's chain. */
    if (wolfSSL_CTX_SetMinRsaKey_Sz(context, RSA_BITS_MIN) != WOLFSSL_SUCCESS) {
        return false;
    }
#endif
    /* Else wolfSSL keeps the session with its keys after the connection, for a resumption. */
    (void)wolfSSL_CTX_set_session_cache_mode(context, WOLFSSL_SESS_CACHE_OFF);
    for (size_t index = 0; index < target->authority_count; ++index) {
        const crux_syslog_certificate_t *authority = &target->authorities[index];
        if (wolfSSL_CTX_load_verify_buffer(context, authority->der, (long)authority->length,
                                           WOLFSSL_FILETYPE_ASN1) != WOLFSSL_SUCCESS) {
            return false;
        }
    }
    wolfSSL_CTX_set_verify(context, WOLFSSL_VERIFY_PEER, check_certificate);
    wolfSSL_CTX_SetIORecv(context, receive);
    wolfSSL_CTX_SetIOSend(context, transmit);
    return true;
}

static bool set_up_name(const crux_syslog_target_t *target)
{
    const char *name = target->server_name;
    if (name[0] == '\0') {
        return true;
    }
    return wolfSSL_UseSNI(connection.session, WOLFSSL_SNI_HOST_NAME, name,
                          (unsigned short)strlen(name)) == WOLFSSL_SUCCESS &&
           (target->authority_count == 0u ||
            wolfSSL_check_domain_name(connection.session, name) == WOLFSSL_SUCCESS);
}

static crux_syslog_error_t start_tls(const crux_syslog_target_t *target)
{
    connection.context = wolfSSL_CTX_new(wolfTLS_client_method());
    if (connection.context == NULL) {
        return CRUX_SYSLOG_ERROR_RESOURCES;
    }
    if (!set_up_context(target)) {
        /* Most likely the bytes of an authority. */
        return target->authority_count > 0u ? CRUX_SYSLOG_ERROR_CERTIFICATE : CRUX_SYSLOG_ERROR_TLS;
    }
    connection.session = wolfSSL_new(connection.context);
    if (connection.session == NULL) {
        return CRUX_SYSLOG_ERROR_RESOURCES;
    }
    if (!set_up_name(target)) {
        return CRUX_SYSLOG_ERROR_TLS;
    }
    int result = wolfSSL_connect(connection.session);
    if (result != WOLFSSL_SUCCESS) {
        return failure_of(wolfSSL_get_error(connection.session, result));
    }
    /* No connection without a certificate that was checked here. */
    return connection.accepted && !connection.refused ? CRUX_SYSLOG_ERROR_NONE
                                                      : CRUX_SYSLOG_ERROR_CERTIFICATE;
}

static void free_connection(void)
{
    wolfSSL_free(connection.session);
    wolfSSL_CTX_free(connection.context);
    if (connection.socket >= 0) {
        (void)zsock_close(connection.socket);
    }
    memset(&connection, 0, sizeof(connection));
    connection.socket = -1;
}

crux_syslog_error_t crux_syslog_transport_open(const crux_syslog_target_t *target, uint8_t host[4])
{
    static bool initialised;
    if (!initialised) {
        if (wolfSSL_Init() != WOLFSSL_SUCCESS || wc_SetTimeCb(now) != 0) {
            return CRUX_SYSLOG_ERROR_RESOURCES;
        }
        initialised = true;
    }
    connection.target = target;
    connection.waits = true;
    connection.deadline_ms = k_uptime_get() + OPEN_MS;
    crux_syslog_error_t error = connect_socket(target, host);
    if (error == CRUX_SYSLOG_ERROR_NONE) {
        error = start_tls(target);
    }
    if (error != CRUX_SYSLOG_ERROR_NONE) {
        free_connection();
    }
    return error;
}

/* Reads what has come, without waiting. A syslog server sends no data (RFC 5425), but TLS has
 * messages of its own, and the end of the connection is one. */
static crux_syslog_error_t read_waiting(void)
{
    char ignored[32];
    int result;
    connection.waits = false;
    do {
        result = wolfSSL_read(connection.session, ignored, sizeof(ignored));
    } while (result > 0);
    connection.waits = true;
    int code = wolfSSL_get_error(connection.session, result);
    if (code == WOLFSSL_ERROR_WANT_READ) {
        return CRUX_SYSLOG_ERROR_NONE;
    }
    return code == WOLFSSL_ERROR_ZERO_RETURN ? CRUX_SYSLOG_ERROR_CLOSED : failure_of(code);
}

crux_syslog_error_t crux_syslog_transport_send(const void *data, size_t length)
{
    connection.deadline_ms = k_uptime_get() + SEND_MS;
    crux_syslog_error_t error = read_waiting();
    if (error == CRUX_SYSLOG_ERROR_NONE) {
        int result = wolfSSL_write(connection.session, data, (int)length);
        if (result != (int)length) {
            error = failure_of(wolfSSL_get_error(connection.session, result));
        }
    }
    connection.ended = connection.ended || error != CRUX_SYSLOG_ERROR_NONE;
    return error;
}

void crux_syslog_transport_close(void)
{
    if (!connection.ended) {
        connection.deadline_ms = k_uptime_get() + CLOSE_MS;
        (void)wolfSSL_shutdown(connection.session); /* close_notify, with no wait for the answer. */
    }
    free_connection();
}
