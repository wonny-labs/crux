/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Host stand-in for MCUboot's bootutil/security_cnt.h and the fault injection hardening types
 * behind it, with the names and prototypes of MCUboot 2.5.2 and the types of its medium and high
 * profiles: fih_int is a structure, so a plain integer in its place does not compile. FIH_RET
 * counts its uses, because a hardened caller stops the boot when a function returns without it.
 */
#ifndef CRUX_TEST_BOOTUTIL_SECURITY_CNT_H
#define CRUX_TEST_BOOTUTIL_SECURITY_CNT_H

#include <stdint.h>

typedef volatile struct {
    volatile int val;
    volatile int msk;
} fih_int;
typedef volatile int fih_ret;

#define FIH_SUCCESS 0x1AAAAAAA
#define FIH_FAILURE 0x15555555

extern unsigned fih_returns;

#define FIH_RET(ret)                                                                               \
    do {                                                                                           \
        fih_returns++;                                                                             \
        return ret;                                                                                \
    } while (0)

static inline fih_int fih_int_encode(int x)
{
    return (fih_int){x, x ^ 0xBEEF};
}

static inline int fih_int_decode(fih_int x)
{
    return x.val;
}

fih_ret boot_nv_security_counter_init(void);
fih_ret boot_nv_security_counter_get(uint32_t image_id, fih_int *security_cnt);
int32_t boot_nv_security_counter_update(uint32_t image_id, uint32_t img_security_cnt);
fih_ret boot_nv_security_counter_is_update_possible(uint32_t image_id, uint32_t img_security_cnt);

#endif /* CRUX_TEST_BOOTUTIL_SECURITY_CNT_H */
