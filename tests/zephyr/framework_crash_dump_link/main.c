/* SPDX-License-Identifier: Apache-2.0 */
#include <crux/app.h>

int main(void)
{
    return crux_framework_start(NULL) == CRUX_FRAMEWORK_OK ? 0 : -1;
}
