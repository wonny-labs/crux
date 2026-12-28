#ifndef PROBE_NETWORK_CLIENT_H
#define PROBE_NETWORK_CLIENT_H

#include <stdint.h>

/* Sample-owned native client; one caller owns setup, rounds and observations. */
int probe_network_init(void);
int probe_network_round(unsigned int trial);
/* Both protocols must succeed and return native resources within the supplied budget. */
int probe_network_pair(unsigned int trial, unsigned int sequence, int64_t deadline_ms);
void probe_network_report(void);

#endif
