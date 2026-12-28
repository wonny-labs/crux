/* SPDX-License-Identifier: Apache-2.0 */
/* Where a start listens: the address of crux_web_config_t, the configured one, or a refusal. The
 * Zephyr server listens on every address for a text that is not an address, so nothing that is not
 * one may reach it. */
#include "web_test.h"

#include <string.h>

static char store[CRUX_WEB_BIND_TEXT_SIZE];
static unsigned parsed;

/* Stands for the platform's parser: IPv4 192.0.2.x and one IPv6 text at the largest length. */
#define LONGEST "2001:0db8:0000:0000:0000:0000:255.255.255.255"
static bool is_address(const char *text)
{
    ++parsed;
    return strncmp(text, "192.0.2.", 8u) == 0 || strcmp(text, LONGEST) == 0;
}

static void fresh(const char *held)
{
    memset(store, 0, sizeof(store));
    memcpy(store, held, strlen(held) + 1u);
    parsed = 0u;
}

static void test_null_means_the_configured_address(void)
{
    fresh("");
    CHECK(crux_web_bind_select(NULL, "192.0.2.1", false, is_address, store) == CRUX_WEB_OK);
    CHECK(strcmp(store, "192.0.2.1") == 0);
    /* An empty configured text is every address, as before the member existed. */
    fresh("");
    CHECK(crux_web_bind_select(NULL, "", false, is_address, store) == CRUX_WEB_OK);
    CHECK(store[0] == '\0' && parsed == 0u);
    /* The refusal of a wrong Kconfig text keeps its result. */
    fresh("192.0.2.300x");
    CHECK(crux_web_bind_select(NULL, "127.0.0.300", false, is_address, store) ==
          CRUX_WEB_ERR_FAILED);
}

static void test_an_address_of_the_caller_replaces_the_configured_one(void)
{
    char text[] = "192.0.2.77";

    fresh("192.0.2.1");
    CHECK(crux_web_bind_select(text, "192.0.2.1", false, is_address, store) == CRUX_WEB_OK);
    /* The text is copied: the caller's need not outlive the call. */
    memset(text, 'x', sizeof(text) - 1u);
    CHECK(strcmp(store, "192.0.2.77") == 0);
    CHECK(strlen(LONGEST) + 1u == CRUX_WEB_BIND_TEXT_SIZE);
    CHECK(crux_web_bind_select(LONGEST, "", false, is_address, store) == CRUX_WEB_OK);
    CHECK(strcmp(store, LONGEST) == 0);
    /* A start that failed leaves nothing behind for the next one. */
    CHECK(crux_web_bind_select(NULL, "192.0.2.1", false, is_address, store) == CRUX_WEB_OK);
    CHECK(strcmp(store, "192.0.2.1") == 0);
}

static void test_anything_else_is_refused_and_changes_nothing(void)
{
    static const char *const refused[] = {
        "", " ", "127.0.0.300", "example.org", LONGEST "0", LONGEST LONGEST};

    for (size_t index = 0; index < sizeof(refused) / sizeof(refused[0]); ++index) {
        fresh("192.0.2.1");
        CHECK(crux_web_bind_select(refused[index], "192.0.2.1", false, is_address, store) ==
              CRUX_WEB_ERR_INVALID_ARGUMENT);
        CHECK(strcmp(store, "192.0.2.1") == 0);
    }
}

/* The server's thread reads the text at each restart, so it may not change under it. */
static void test_the_address_is_fixed_once_a_start_succeeded(void)
{
    fresh("192.0.2.77");
    CHECK(crux_web_bind_select("192.0.2.77", "", true, is_address, store) == CRUX_WEB_OK);
    CHECK(crux_web_bind_select("192.0.2.78", "", true, is_address, store) == CRUX_WEB_ERR_FAILED);
    CHECK(crux_web_bind_select(NULL, "", true, is_address, store) == CRUX_WEB_ERR_FAILED);
    CHECK(strcmp(store, "192.0.2.77") == 0);
}

int main(void)
{
    test_null_means_the_configured_address();
    test_an_address_of_the_caller_replaces_the_configured_one();
    test_anything_else_is_refused_and_changes_nothing();
    test_the_address_is_fixed_once_a_start_succeeded();
    return access_test_finish("web bind");
}
