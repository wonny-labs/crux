#ifndef MQTT_PUBLISHER_H
#define MQTT_PUBLISHER_H
#include <stddef.h>
/* Connects to the configured broker over TLS, publishes one message with QoS 1 and disconnects.
 * Returns 0 once the broker acknowledged the message, or a negative errno. Every wait is limited.
 * Call it from one thread at a time. */
int mqtt_publisher_publish(const void *payload, size_t size);
#endif
