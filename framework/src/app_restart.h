/* SPDX-License-Identifier: Apache-2.0 */
#ifndef APP_RESTART_H
#define APP_RESTART_H

/*
 * The framework's own restart after an alarm that lasts (alarm_reset.h), on the reboot thread once
 * the application has stopped: the record, the checks for a fault and the reset of
 * crux_app_restart() (<crux/app.h>). The next boot reports the name, of at most 15 bytes. It
 * returns only when no reset happened, and the record is then withdrawn.
 */
void crux_framework_restart_after_alarm(const char *name);

#endif
