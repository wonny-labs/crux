#ifndef CRUX_SAMPLE_NATIVE_LOGGER_H
#define CRUX_SAMPLE_NATIVE_LOGGER_H

#include <stddef.h>

/* Sample-owned observations of the native, statically allocated logger. */
struct probe_logger_resources {
    unsigned int found;
    int status;
    size_t usable;
    size_t unused;
    int priority;
};

struct probe_logger_resources probe_logger_resources_get(void);

#endif
