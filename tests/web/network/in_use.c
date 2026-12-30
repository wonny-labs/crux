/* SPDX-License-Identifier: Apache-2.0 */
/* The answer of PUT /api/v1/network when the service refuses the network of a second interface
 * (<crux/network_settings_second.h>). This image has no second interface, so the service's answer
 * is wrapped here; tests/network_settings/second.c has the service that gives it. */
#include "network_web.h"

// NOLINTBEGIN(bugprone-reserved-identifier): GNU linker wrapping ABI
crux_network_result_t __wrap_crux_network_settings_request(crux_access_session_t session,
                                                           const crux_network_settings_t *settings,
                                                           crux_network_findings_t *findings);
// NOLINTEND(bugprone-reserved-identifier)

crux_network_result_t __wrap_crux_network_settings_request(crux_access_session_t session,
                                                           const crux_network_settings_t *settings,
                                                           crux_network_findings_t *findings)
{
    (void)session;
    (void)settings;
    findings->count = 1u;
    findings->items[0].field = CRUX_NETWORK_FIELD_ADDRESS;
    findings->items[0].problem = CRUX_NETWORK_PROBLEM_SUBNET_IN_USE;
    return CRUX_NETWORK_ERR_REJECTED;
}

static void the_address_breaks_a_rule_that_the_client_cannot_check(void)
{
    web_net_setup();
    web_net_expect_body(
        web_net_put(web_net_jar("both"), "{\"address\":\"198.18.0.20\",\"prefix_length\":24}"), 400,
        "{\"code\":\"invalid_field\",\"fields\":[{\"name\":\"address\",\"code\":\"rule_not_met\"}]"
        "}");
}

int main(void)
{
    net_run_case("the address breaks a rule that the client cannot check",
                 the_address_breaks_a_rule_that_the_client_cannot_check);
    return net_finish("web_network_in_use");
}
