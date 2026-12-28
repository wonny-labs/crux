/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Stops the build of a CONFIG_CRUX_ACCESS image whose wolfPSA lock would not lock. It holds no
 * code. access_psa_lock.cmake compiles it as a source of the wolfCrypt library and of the wolfPSA
 * library, so it sees the settings that each of them is compiled with, whatever defined them.
 *
 * wolfPSA's lock is a wolfCrypt mutex (wolfPSA src/psa_lock.h). With SINGLE_THREADED that mutex is
 * an int and locking it does nothing and reports success (wolfSSL wolfcrypt/src/wc_port.c).
 */
#include <wolfssl/wolfcrypt/settings.h>

#ifdef SINGLE_THREADED
#error "CONFIG_CRUX_ACCESS on wolfPSA needs a multi-threaded wolfCrypt: SINGLE_THREADED is defined"
#endif

/* The Kconfig option, or the portable switch that src/psa_lock.h derives from it. */
#if !defined(CONFIG_WOLFPSA_THREAD_SAFE) && !defined(WOLFPSA_THREAD_SAFE)
#error "CONFIG_CRUX_ACCESS on wolfPSA needs its lock: WOLFPSA_THREAD_SAFE is not defined"
#endif
