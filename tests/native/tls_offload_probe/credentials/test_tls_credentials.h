/* TEST ONLY. The DER forms of a self-signed P-256 certificate and its private key, which each build
 * generates (test_tls_credentials.cmake), so that native_sim TLS tests have a declared input. The
 * host clients trust the build's tls_test_credentials/test-server.crt. No product or target image
 * may use them. See credentials/README.md.
 */
#ifndef CRUX_TEST_TLS_CREDENTIALS_H
#define CRUX_TEST_TLS_CREDENTIALS_H

#ifndef CONFIG_BOARD_NATIVE_SIM
#error "This test certificate is CA:TRUE for 100 years and its key is unprotected: native_sim only"
#else

static const unsigned char crux_test_tls_certificate[] = {
#include "test-server.crt.inc"
};

static const unsigned char crux_test_tls_private_key[] = {
#include "test-server.key.inc"
};

#endif

#endif
