/* SPDX-License-Identifier: Apache-2.0 */
/* A stand-in for the Zephyr header of this name, for test_retained_zephyr.c only: the one node that
 * retained_zephyr.c looks up exists. */
#ifndef STAND_IN_DEVICETREE_H
#define STAND_IN_DEVICETREE_H

#define DT_NODELABEL(label) stand_in_region
#define DT_NODE_HAS_STATUS_OKAY(node) 1

#endif
