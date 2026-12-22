/* SPDX-License-Identifier: Apache-2.0 */
/* The account and key commands on the real crux_access core, with its fake ports and a fake store,
 * on both channels: each change shows in the next account list, a session without access.manage
 * changes nothing, Access's own refusals reach the user as fixed lines, Access emits one event per
 * change, and no password or key reaches an event or the output. */
#include "access_test.h"
#include "account_suites.h"
#include "fake_events.h"
#include "fake_transport.h"

#include <crux_cli_adapter.h>

#define CHECK_TEXT(actual, expected)                                                               \
    do {                                                                                           \
        ++access_test_checks;                                                                      \
        const char *cli_actual = (actual);                                                         \
        const char *cli_expected = (expected);                                                     \
        if (strcmp(cli_actual, cli_expected) != 0) {                                               \
            printf("FAIL %s:%d:\n  got      [%s]\n  expected [%s]\n", __FILE__, __LINE__,          \
                   cli_actual, cli_expected);                                                      \
            ++access_test_failures;                                                                \
        }                                                                                          \
    } while (0)

#define ADMIN ACCESS_TEST_ADMIN
#define USER ACCESS_TEST_USER
#define PASSWORD ACCESS_TEST_PASSWORD
#define NEW_PASSWORD "hunter2 new account password"

/* Public key lines from an independent encoder (Python's base64 module). Filler key bytes: no
 * private key exists for them. */
#define KEY_ONE "ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIBERERERERERERERERERERERERERERERERERERERERER"
#define KEY_TWO "ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIERERERERERERERERERERERERERERERERERERERERERE"
#define KEY_THREE "ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIFVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVVV"
#define KEY_ECDSA                                                                                  \
    "ecdsa-sha2-nistp256 "                                                                         \
    "AAAAE2VjZHNhLXNoYTItbmlzdHAyNTYAAAAIbmlzdHAyNTYAAABBBCIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIi" \
    "IiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiI="
#define KEY_RSA "ssh-rsa AAAAB3NzaC1yc2EAAAADAQABAAAAEQAzMzMzMzMzMzMzMzMzMzMz"

void crux_cli_test_reset(void);

static cli_fake_t fake;
static crux_cli_context_t context;

static bool contains(const void *memory, size_t size, const char *needle)
{
    const char *bytes = memory;
    size_t length = strlen(needle);
    for (size_t index = 0; index + length <= size; ++index) {
        if (memcmp(bytes + index, needle, length) == 0) {
            return true;
        }
    }
    return false;
}

static void begin(void)
{
    crux_cli_test_reset();
    cli_fake_reset(&fake);
    cli_fake_events_clear();
    memset(&context, 0xA5, sizeof(context));
    CHECK(crux_cli_init(NULL, NULL, 0) == CRUX_CLI_OK);
    access_test_boot_with_admin();
}

/* Runs one line through exec, and returns its output. */
static const char *run(crux_access_session_t session, crux_access_channel_t channel,
                       const char *line, int *status)
{
    cli_fake_reset(&fake);
    crux_cli_io_t io = cli_fake_io(&fake, false);
    *status = -1;
    (void)crux_cli_exec(&context, &io, channel, session, line, strlen(line), status);
    return fake.output;
}

/* Runs a session with this input, and returns its output. */
static const char *serve(crux_access_session_t session, crux_access_channel_t channel,
                         const char *input, crux_cli_result_t *result)
{
    cli_fake_reset(&fake);
    cli_fake_input(&fake, input);
    crux_cli_io_t io = cli_fake_io(&fake, false);
    *result = crux_cli_run(&context, &io, channel, session);
    return fake.output;
}

static const char *list(crux_access_session_t session)
{
    int status = -1;
    const char *output = run(session, CRUX_ACCESS_CHANNEL_SERIAL, "account list", &status);
    CHECK(status == 0);
    return output;
}

/* --- Each change on each channel, shown by the next list, with one event each --- */

static void changes_on_channel(crux_access_channel_t channel, const crux_access_origin_t *origin)
{
    begin();
    crux_access_session_t admin = access_test_session(ADMIN, PASSWORD, origin);
    access_fake_events_clear();
    crux_cli_result_t result = CRUX_CLI_OK;
    int status = -1;

    /* create, in a session, because it prompts. */
    CHECK_TEXT(serve(admin, channel, "account create bob viewer\n" NEW_PASSWORD "\n" NEW_PASSWORD "\n",
                     &result),
               "> password: repeat: account created\n> ");
    CHECK(result == CRUX_CLI_ERR_OUTPUT);
    CHECK_TEXT(list(admin), "admin administrator enabled keys=0\nbob viewer enabled keys=0\n");
    /* The new account works with the password typed at the prompt. */
    crux_access_session_t bob = {0};
    CHECK(access_test_login("bob", NEW_PASSWORD, &access_test_web, &bob) == CRUX_ACCESS_OK);
    crux_access_logout(&bob);

    CHECK_TEXT(run(admin, channel, "account role bob operator", &status), "role set\n");
    CHECK(status == 0);
    CHECK_TEXT(list(admin), "admin administrator enabled keys=0\nbob operator enabled keys=0\n");

    CHECK_TEXT(run(admin, channel, "account key add bob " KEY_ONE " bob@laptop", &status),
               "key added\n");
    CHECK(status == 0);
    CHECK_TEXT(run(admin, channel, "account key add bob " KEY_ECDSA, &status), "key added\n");
    CHECK(status == 0);
    CHECK_TEXT(list(admin), "admin administrator enabled keys=0\nbob operator enabled keys=2\n");

    /* The key added is the key Access now finds, byte for byte. */
    static const uint8_t blob[] = ACCESS_TEST_ED25519_KEY(0x11);
    uint32_t retry_after_ms = 0;
    CHECK(crux_access_key_is_authorised("bob", blob, sizeof(blob), false, &access_test_ssh,
                                        &retry_after_ms) == CRUX_ACCESS_OK);

    CHECK_TEXT(run(admin, channel, "account key remove bob " KEY_ONE, &status), "key removed\n");
    CHECK(status == 0);
    CHECK_TEXT(list(admin), "admin administrator enabled keys=0\nbob operator enabled keys=1\n");

    CHECK_TEXT(run(admin, channel, "account remove bob", &status), "account removed\n");
    CHECK(status == 0);
    CHECK_TEXT(list(admin), "admin administrator enabled keys=0\n");

    /* Access emitted exactly one event for each change, and no refusal. */
    CHECK(access_fake_event_count_of(CRUX_ACCESS_EVENT_ACCOUNT_CREATED) == 1);
    CHECK(access_fake_event_count_of(CRUX_ACCESS_EVENT_ACCOUNT_ROLE_CHANGED) == 1);
    CHECK(access_fake_event_count_of(CRUX_ACCESS_EVENT_ACCOUNT_KEY_ADDED) == 2);
    CHECK(access_fake_event_count_of(CRUX_ACCESS_EVENT_ACCOUNT_KEY_REMOVED) == 1);
    CHECK(access_fake_event_count_of(CRUX_ACCESS_EVENT_ACCOUNT_REMOVED) == 1);
    CHECK(access_fake_event_count_of(CRUX_ACCESS_EVENT_CHANGE_REJECTED) == 0);
    CHECK(access_fake_event_count_of(CRUX_ACCESS_EVENT_CHANGE_FAILED) == 0);
    CHECK(access_fake_event_count_of(CRUX_ACCESS_EVENT_PERMISSION_DENIED) == 0);
    /* Each change event names the actor, the target and the channel. */
    for (size_t index = 0; index < access_fake_event_count(); ++index) {
        const crux_access_event_t *event = access_fake_event(index);
        if (event->type == CRUX_ACCESS_EVENT_ACCOUNT_CREATED ||
            event->type == CRUX_ACCESS_EVENT_ACCOUNT_KEY_ADDED) {
            CHECK_TEXT(event->actor, ADMIN);
            CHECK_TEXT(event->account, "bob");
            CHECK(event->origin.channel == channel);
        }
    }
    CHECK(cli_fake_event_count() == 0);
    crux_access_logout(&admin);
}

static void changes(void)
{
    changes_on_channel(CRUX_ACCESS_CHANNEL_SERIAL, &access_test_serial);
    changes_on_channel(CRUX_ACCESS_CHANNEL_SSH, &access_test_ssh);
}

/* --- A session without access.manage changes nothing --- */

static void refused_without_permission(void)
{
    static const char *const lines[] = {
        "account create bob viewer",
        ("account remove " ADMIN),
        ("account role " ADMIN " viewer"),
        ("account key add " USER " " KEY_ONE),
        ("account key remove " USER " " KEY_ONE),
    };
    const crux_access_channel_t channels[] = {CRUX_ACCESS_CHANNEL_SERIAL, CRUX_ACCESS_CHANNEL_SSH};
    for (size_t channel = 0; channel < 2; ++channel) {
        begin();
        crux_access_session_t admin = access_test_session(ADMIN, PASSWORD, &access_test_web);
        access_test_create_user(admin);
        static char before[512];
        snprintf(before, sizeof(before), "%s", list(admin));
        crux_access_session_t user = access_test_session(USER, PASSWORD, &access_test_ssh);
        access_fake_events_clear();
        for (size_t index = 0; index < sizeof(lines) / sizeof(lines[0]); ++index) {
            int status = -1;
            /* The same words and status as any unknown command. */
            CHECK_TEXT(run(user, channels[channel], lines[index], &status), "unknown command\n");
            CHECK(status == 127);
        }
        /* In a session, no password is asked for: the typed password is just an unknown line. */
        crux_cli_result_t result = CRUX_CLI_OK;
        CHECK_TEXT(serve(user, channels[channel],
                         "account create bob viewer\n" NEW_PASSWORD "\n" NEW_PASSWORD "\n", &result),
                   "> unknown command\n> unknown command\n> unknown command\n> ");
        CHECK_TEXT(list(admin), before);
        /* Access recorded one denial for each, and no change or refusal of a change. */
        CHECK(access_fake_event_count_of(CRUX_ACCESS_EVENT_PERMISSION_DENIED) == 6);
        CHECK(access_fake_event_count_of(CRUX_ACCESS_EVENT_ACCOUNT_CREATED) == 0);
        CHECK(access_fake_event_count_of(CRUX_ACCESS_EVENT_ACCOUNT_REMOVED) == 0);
        CHECK(access_fake_event_count_of(CRUX_ACCESS_EVENT_ACCOUNT_ROLE_CHANGED) == 0);
        CHECK(access_fake_event_count_of(CRUX_ACCESS_EVENT_ACCOUNT_KEY_ADDED) == 0);
        CHECK(access_fake_event_count_of(CRUX_ACCESS_EVENT_ACCOUNT_KEY_REMOVED) == 0);
        CHECK(access_fake_event_count_of(CRUX_ACCESS_EVENT_CHANGE_REJECTED) == 0);
        crux_access_logout(&user);
        crux_access_logout(&admin);
    }
}

/* --- Access's refusals, as the user sees them --- */

static void expect_line(crux_access_session_t session, const char *line, const char *output)
{
    int status = -1;
    CHECK_TEXT(run(session, CRUX_ACCESS_CHANNEL_SSH, line, &status), output);
    CHECK(status == 1);
}

static void expect_create(crux_access_session_t session, const char *line, const char *password,
                          const char *output)
{
    static char input[256];
    static char expected[256];
    snprintf(input, sizeof(input), "%s\n%s\n%s\n", line, password, password);
    snprintf(expected, sizeof(expected), "> password: repeat: %s> ", output);
    crux_cli_result_t result = CRUX_CLI_OK;
    CHECK_TEXT(serve(session, CRUX_ACCESS_CHANNEL_SERIAL, input, &result), expected);
}

static void access_refusals(void)
{
    begin();
    crux_access_session_t admin = access_test_session(ADMIN, PASSWORD, &access_test_serial);
    access_test_create_user(admin);

    expect_create(admin, "account create " ADMIN " viewer", PASSWORD, "account exists\n");
    expect_create(admin, "account create bob no-such-role", PASSWORD, "invalid name or role\n");
    expect_create(admin, "account create Bad!Name viewer", PASSWORD, "invalid name or role\n");
    expect_create(admin, "account create bob viewer", "short", "password not accepted\n");

    expect_line(admin, "account remove nobody", "no such account\n");
    expect_line(admin, "account remove " ADMIN, "last administrator, not changed\n");
    expect_line(admin, "account role " ADMIN " viewer", "last administrator, not changed\n");
    expect_line(admin, "account role " USER " no-such-role", "invalid name or role\n");
    expect_line(admin, "account role nobody viewer", "no such account\n");

    expect_line(admin, "account key add nobody " KEY_ONE, "no such account\n");
    expect_line(admin, "account key add " USER " " KEY_RSA, "invalid name or key\n");
    int status = -1;
    CHECK_TEXT(run(admin, CRUX_ACCESS_CHANNEL_SSH, "account key add " USER " " KEY_ONE, &status),
               "key added\n");
    expect_line(admin, "account key add " USER " " KEY_ONE, "key already added\n");
    CHECK_TEXT(run(admin, CRUX_ACCESS_CHANNEL_SSH, "account key add " USER " " KEY_TWO, &status),
               "key added\n");
    expect_line(admin, "account key add " USER " " KEY_THREE, "key table full\n");
    expect_line(admin, "account key remove " USER " " KEY_THREE, "no such account or key\n");
    expect_line(admin, "account key remove nobody " KEY_ONE, "no such account or key\n");

    /* Each refusal changed nothing. */
    CHECK_TEXT(list(admin), "admin administrator enabled keys=0\nalice operator enabled keys=2\n");

    /* The account table fills. */
    static char line[64];
    size_t count = 2;
    while (count < CRUX_ACCESS_ACCOUNT_MAX) {
        snprintf(line, sizeof(line), "account create user-%u viewer", (unsigned)count);
        expect_create(admin, line, PASSWORD, "account created\n");
        count += 1;
    }
    expect_create(admin, "account create one-too-many viewer", PASSWORD, "account table full\n");
    crux_access_logout(&admin);
}

static void removing_own_account(void)
{
    /* With another administrator left, Access removes the caller's own account and ends its
     * session, so the session stops at its next line. */
    begin();
    crux_access_session_t admin = access_test_session(ADMIN, PASSWORD, &access_test_web);
    CHECK(crux_access_account_create(admin, "second", "administrator", PASSWORD, strlen(PASSWORD)) ==
          CRUX_ACCESS_OK);
    crux_access_session_t second = access_test_session("second", PASSWORD, &access_test_serial);
    crux_cli_result_t result = CRUX_CLI_OK;
    CHECK_TEXT(serve(second, CRUX_ACCESS_CHANNEL_SERIAL, "account remove second\nhelp\n", &result),
               "> account removed\n> session ended\n");
    CHECK(result == CRUX_CLI_ERR_DENIED);
    CHECK_TEXT(list(admin), "admin administrator enabled keys=0\n");
    /* The last administrator cannot remove itself. */
    expect_line(admin, "account remove " ADMIN, "last administrator, not changed\n");
    crux_access_logout(&admin);
}

/* --- Nothing secret in events or output --- */

static void secrets_stay_out(void)
{
    begin();
    crux_access_session_t admin = access_test_session(ADMIN, PASSWORD, &access_test_ssh);
    access_fake_events_clear();
    crux_cli_result_t result = CRUX_CLI_OK;
    (void)serve(admin, CRUX_ACCESS_CHANNEL_SSH,
                "account create bob viewer\n" NEW_PASSWORD "\n" NEW_PASSWORD "\n"
                "account create carol viewer\n" NEW_PASSWORD "\nhunter2 a different one\n"
                "account create bob viewer\n" NEW_PASSWORD "\n" NEW_PASSWORD "\n"
                "account key add bob " KEY_ONE "\n"
                "account key add bob " KEY_ONE "\n"
                "account key add bob " KEY_RSA "\n"
                "account key remove bob " KEY_ONE "\n"
                "account key remove bob " KEY_ONE "\n",
                &result);
    CHECK(strstr(fake.output, "account created\n") != NULL);
    CHECK(strstr(fake.output, "key removed\n") != NULL);
    /* The input is not echoed here, so the output holds only prompts and results. */
    CHECK(!contains(fake.output, fake.output_length, "hunter2"));
    CHECK(!contains(fake.output, fake.output_length, "AAAAC3Nz"));
    CHECK(!contains(fake.output, fake.output_length, "AAAAB3Nz"));
    /* Successes and refusals were recorded, and no event field holds a password or a key. */
    CHECK(access_fake_event_count_of(CRUX_ACCESS_EVENT_ACCOUNT_CREATED) == 1);
    CHECK(access_fake_event_count_of(CRUX_ACCESS_EVENT_CHANGE_REJECTED) >= 2);
    for (size_t index = 0; index < access_fake_event_count(); ++index) {
        const crux_access_event_t *event = access_fake_event(index);
        CHECK(!contains(event, sizeof(*event), "hunter2"));
        CHECK(!contains(event, sizeof(*event), "AAAA"));
        CHECK(!contains(event, sizeof(*event), "\x11\x11\x11\x11\x11\x11\x11\x11"));
        CHECK(!contains(event, sizeof(*event), "ssh-"));
    }
    for (size_t index = 0; index < cli_fake_event_count(); ++index) {
        const crux_cli_event_t *event = cli_fake_event(index);
        CHECK(!contains(event, sizeof(*event), "hunter2"));
        CHECK(!contains(event, sizeof(*event), "AAAA"));
    }
    /* Nothing typed stays in the session's memory. */
    CHECK(!contains(&context, sizeof(context), "hunter2"));
    crux_access_logout(&admin);
}

void cli_accounts_real_suite(void)
{
    changes();
    refused_without_permission();
    access_refusals();
    removing_own_account();
    secrets_stay_out();
}
