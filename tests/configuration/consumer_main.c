#include "fault_provider.h"

#include <stdio.h>

int consumer_configuration_scenario(void);
int main(void)
{
    config_fault_reset();
    int result = consumer_configuration_scenario();
    printf("CONFIGURATION_CONSUMER_%s result=%d\n", result ? "FAIL" : "PASS", result);
    return result ? 1 : 0;
}
