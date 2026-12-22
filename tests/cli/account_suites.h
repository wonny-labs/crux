/* SPDX-License-Identifier: Apache-2.0 */
/* The account and key command suites. They run inside the permissions and login_real executables,
 * whose main functions call them before reporting the totals. */
#ifndef CRUX_CLI_ACCOUNT_SUITES_H
#define CRUX_CLI_ACCOUNT_SUITES_H

/* accounts.c, on the scripted access control. */
void cli_accounts_suite(void);
/* accounts_real.c, on the real core. */
void cli_accounts_real_suite(void);

#endif
