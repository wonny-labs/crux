#ifndef PROBE_DEVICE_INPUT_H
#define PROBE_DEVICE_INPUT_H

/* Native sample integration; one worker owns init/read. No platform API. */
int probe_device_init(void);
int probe_device_read(int *pressed);

#endif
