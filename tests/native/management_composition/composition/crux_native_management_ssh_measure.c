/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The SSH-MEASURE line of the native_sim services image: crux_native_management_ssh_report() in
 * crux_native_management_ssh.h. It reads the wolfSSH provider's stack probe, a private test hook
 * that exists only with CRUX_SSH_WOLF_TESTING, so it sits apart from the start, which uses the
 * public <crux/ssh_zephyr.h> only. Test only: ssh.cmake adds it to a declared test image.
 *
 * With Mbed TLS it also reports the peak of Mbed TLS's own heap and of the PSA core's key slots,
 * which TLS handshakes, Access and SSH share. A slot fills only when a key is made, so ssh.cmake
 * wraps the functions that make one and the peak is exact. On Zephyr's own TCP it reports the
 * packet pools.
 */
#include "crux_native_management_ssh.h"

#include "crux_ssh_wolf_provider.h"

#include <string.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/sys_heap.h>

#if defined(CONFIG_PSA_CRYPTO_PROVIDER_MBEDTLS)
#include <mbedtls/memory_buffer_alloc.h>
#include <psa/crypto.h>
#include <psa/crypto_extra.h>

static size_t slots_peak;
static size_t keys_refused;

static size_t slots_used(void)
{
    mbedtls_psa_stats_t stats;

    mbedtls_psa_get_stats(&stats);
    return MBEDTLS_PSA_KEY_SLOT_COUNT - stats.MBEDTLS_PRIVATE(empty_slots);
}

static psa_status_t count_slots(psa_status_t status)
{
    const size_t used = slots_used();

    if (status == PSA_ERROR_INSUFFICIENT_MEMORY) {
        keys_refused += 1;
    }
    if (used > slots_peak) {
        slots_peak = used;
    }
    return status;
}

psa_status_t __real_psa_import_key(const psa_key_attributes_t *attributes, const uint8_t *data,
                                   size_t length, mbedtls_svc_key_id_t *key);
psa_status_t __wrap_psa_import_key(const psa_key_attributes_t *attributes, const uint8_t *data,
                                   size_t length, mbedtls_svc_key_id_t *key);
psa_status_t __real_psa_generate_key(const psa_key_attributes_t *attributes,
                                     mbedtls_svc_key_id_t *key);
psa_status_t __wrap_psa_generate_key(const psa_key_attributes_t *attributes,
                                     mbedtls_svc_key_id_t *key);

psa_status_t __wrap_psa_import_key(const psa_key_attributes_t *attributes, const uint8_t *data,
                                   size_t length, mbedtls_svc_key_id_t *key)
{
    return count_slots(__real_psa_import_key(attributes, data, length, key));
}

psa_status_t __wrap_psa_generate_key(const psa_key_attributes_t *attributes,
                                     mbedtls_svc_key_id_t *key)
{
    return count_slots(__real_psa_generate_key(attributes, key));
}

static void report_mbedtls(void)
{
    static size_t last[4];
    size_t now[4] = {0, slots_peak, slots_used(), keys_refused};
    size_t blocks = 0;

    mbedtls_memory_buffer_alloc_max_get(&now[0], &blocks);
    if (memcmp(now, last, sizeof(now)) == 0) {
        return;
    }
    memcpy(last, now, sizeof(now));
    printk("MBEDTLS-MEASURE heap_peak=%zu heap_size=%d key_slots_peak=%zu key_slots_now=%zu "
           "keys_refused=%zu key_slots=%d\n",
           now[0], CONFIG_MBEDTLS_HEAP_SIZE, now[1], now[2], now[3], MBEDTLS_PSA_KEY_SLOT_COUNT);
}
#else
static void report_mbedtls(void)
{
}
#endif

#if defined(CONFIG_NET_BUF_POOL_USAGE) && defined(CONFIG_MEM_SLAB_TRACE_MAX_UTILIZATION)
#include <zephyr/net/net_pkt.h>

/* The most that each packet pool of Zephyr's own TCP ever held, of its size. */
static void report_pools(void)
{
    static size_t last[4];
    struct k_mem_slab *rx;
    struct k_mem_slab *tx;
    struct net_buf_pool *rx_data;
    struct net_buf_pool *tx_data;

    net_pkt_get_info(&rx, &tx, &rx_data, &tx_data);
    const size_t now[4] = {k_mem_slab_max_used_get(rx), k_mem_slab_max_used_get(tx),
                           net_buf_get_max_used(rx_data), net_buf_get_max_used(tx_data)};
    if (memcmp(now, last, sizeof(now)) == 0) {
        return;
    }
    memcpy(last, now, sizeof(now));
    printk("POOL-MEASURE rx_packets=%zu/%d tx_packets=%zu/%d rx_buffers=%zu/%d tx_buffers=%zu/%d\n",
           now[0], CONFIG_NET_PKT_RX_COUNT, now[1], CONFIG_NET_PKT_TX_COUNT, now[2],
           CONFIG_NET_BUF_RX_COUNT, now[3], CONFIG_NET_BUF_TX_COUNT);
}
#else
static void report_pools(void)
{
}
#endif

/* In Zephyr's malloc.c, with no header of its own at this revision. */
int malloc_runtime_stats_get(struct sys_memory_stats *stats);

void crux_native_management_ssh_report(void)
{
    struct sys_memory_stats stats = {0};
    size_t worker = 0;
    size_t listener = 0;

    static size_t last[4];
    size_t now[4];

    report_mbedtls();
    report_pools();
    (void)malloc_runtime_stats_get(&stats);
    crux_ssh_wolf_test_stack_used(&worker, &listener);
    now[0] = stats.max_allocated_bytes;
    now[1] = stats.allocated_bytes;
    now[2] = worker;
    now[3] = listener;
    if (memcmp(now, last, sizeof(now)) == 0) {
        return;
    }
    memcpy(last, now, sizeof(now));
    printk("SSH-MEASURE heap_peak=%zu heap_now=%zu worker_stack_used=%zu listener_stack_used=%zu\n",
           stats.max_allocated_bytes, stats.allocated_bytes, worker, listener);
}
