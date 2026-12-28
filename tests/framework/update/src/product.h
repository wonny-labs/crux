/* SPDX-License-Identifier: Apache-2.0 */
#ifndef PRODUCT_H
#define PRODUCT_H

/* What the scenario supplies as a product does, and the images that its test uploads. */

#include <stddef.h>
#include <stdint.h>

typedef struct {
    const uint8_t *bytes;
    size_t size;
} product_image_t;

/* The image that runs at the first start, version 1.0.0. */
product_image_t product_running_image(void);
/* Version 1.1.0, signed with the key that the scenario trusts. */
product_image_t product_update_image(void);
/* Version 1.3.0, signed with the scenario's standby key. */
product_image_t product_next_image(void);
/* Version 1.2.0, signed with a key that the scenario does not trust. */
product_image_t product_foreign_image(void);

#endif
