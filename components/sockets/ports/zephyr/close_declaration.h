#ifndef CRUX_SOCKETS_ZEPHYR_CLOSE_DECLARATION_H
#define CRUX_SOCKETS_ZEPHYR_CLOSE_DECLARATION_H
/* Pinned Zephyr unistd.h hides these standard declarations behind POSIX_API,
 * although POSIX_DEVICE_IO supplies close() and POSIX_NETWORKING supplies
 * gethostname(). Remove each when the supported upstream header exposes it
 * for that narrower option. A declaration does not qualify the facility. */
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
int close(int descriptor);
int gethostname(char *name, size_t length);
#ifdef __cplusplus
}
#endif
#endif
