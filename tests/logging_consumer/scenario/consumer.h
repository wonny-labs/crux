#ifndef CRUX_LOGGING_CONSUMER_H
#define CRUX_LOGGING_CONSUMER_H
#include <crux/logging.h>
#include <stdbool.h>
/* Emits one state record. OK is not a delivery acknowledgement. */
crux_status_t logging_consumer_state(bool healthy);
#endif
