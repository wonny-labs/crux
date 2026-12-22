/* SPDX-License-Identifier: Apache-2.0 */
/* The account and key commands on the scripted access control: each Access result has its line,
 * the arguments reach Access unchanged, key lines are parsed, the password is read without echo,
 * and each command is hidden from a session without access.manage. accounts_real.c runs them on
 * the real core. */
#include "account_suites.h"
#include "cli_session_test.h"

/* Public key lines, encoded by an independent encoder (Python's base64 module). The key bytes are
 * filler: no private key exists for them. */
#define ED25519_B64 "AAAAC3NzaC1lZDI1NTE5AAAAIBERERERERERERERERERERERERERERERERERERERERER"
#define ECDSA_B64                                                                                  \
    "AAAAE2VjZHNhLXNoYTItbmlzdHAyNTYAAAAIbmlzdHAyNTYAAABBBCIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIi" \
    "IiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiI="
/* The same with a nonzero pad bit, which RFC 4648 section 3.5 lets a decoder refuse. */
#define ECDSA_B64_PAD_BITS                                                                         \
    "AAAAE2VjZHNhLXNoYTItbmlzdHAyNTYAAAAIbmlzdHAyNTYAAABBBCIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIi" \
    "IiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiIiJ="
#define RSA_B64 "AAAAB3NzaC1yc2EAAAADAQABAAAAEQAzMzMzMzMzMzMzMzMzMzMz"

#define ED25519_LENGTH 51u
#define ECDSA_LENGTH 104u
#define RSA_LENGTH 39u

static void begin(void)
{
    cli_test_begin();
    CHECK(crux_cli_init(NULL, NULL, 0) == CRUX_CLI_OK);
}

static void begin_manager(void)
{
    begin();
    cli_test_grant(CRUX_ACCESS_PERMISSION_MANAGE);
}

static unsigned change_calls(void)
{
    return cli_fake_access.create_calls + cli_fake_access.remove_calls +
           cli_fake_access.role_calls + cli_fake_access.key_add_calls +
           cli_fake_access.key_remove_calls;
}

/* --- Hidden without the permission --- */

static void hidden_without_permission(void)
{
    static const char *const lines[] = {
        "account create bob viewer",
        "account remove bob",
        "account role bob operator",
        ("account key add bob ssh-ed25519 " ED25519_B64),
        ("account key remove bob ssh-ed25519 " ED25519_B64),
    };
    for (size_t index = 0; index < sizeof(lines) / sizeof(lines[0]); ++index) {
        /* Over SSH exec: the same words and status as an unknown command. */
        begin();
        cli_test_grant("status.read");
        int status = -1;
        CHECK(cli_test_exec(lines[index], CRUX_ACCESS_CHANNEL_SSH, &status) == CRUX_CLI_OK);
        CHECK(status == 127);
        CHECK_TEXT(cli_test_output(), "unknown command\n");
        CHECK(change_calls() == 0);
        CHECK(cli_fake_access.check_denials == 1);
        /* On serial, in a session: no password prompt, so what follows is read as commands. */
        begin();
        cli_fake_input(&cli_test_fake, lines[index]);
        CHECK(cli_test_session("\nsecret-pass-word\nsecret-pass-word\n", false,
                               CRUX_ACCESS_CHANNEL_SERIAL) == CRUX_CLI_ERR_OUTPUT);
        CHECK_TEXT(cli_test_output(),
                   "> unknown command\n> unknown command\n> unknown command\n> ");
        CHECK(change_calls() == 0);
    }

    /* help lists them to a manager, in the built-in order, and to no one else. */
    begin();
    int status = -1;
    CHECK(cli_test_exec("help", CRUX_ACCESS_CHANNEL_SERIAL, &status) == CRUX_CLI_OK);
    CHECK(strstr(cli_test_output(), "account") == NULL);
    begin_manager();
    CHECK(cli_test_exec("help", CRUX_ACCESS_CHANNEL_SERIAL, &status) == CRUX_CLI_OK);
    CHECK_TEXT(cli_test_output(), "help - list commands, or describe one\n"
                                  "logout - end this session\n"
                                  "passwd - change your password\n"
                                  "account list - list accounts\n"
                                  "account create - create an account with a role\n"
                                  "account remove - remove an account and end its sessions\n"
                                  "account role - set an account's role\n"
                                  "account key - add or remove an SSH public key\n");
    /* A forced password change holds them back too. */
    begin_manager();
    cli_fake_access.must_change = true;
    CHECK(cli_test_exec("account remove bob", CRUX_ACCESS_CHANNEL_SSH, &status) == CRUX_CLI_OK);
    CHECK(status == 127);
    CHECK(change_calls() == 0);
}

/* --- account create --- */

static void create_rows(void)
{
    static const struct {
        crux_access_result_t result;
        const char *line;
    } rows[] = {
        {CRUX_ACCESS_OK, "account created\n"},
        {CRUX_ACCESS_ERR_ALREADY_EXISTS, "account exists\n"},
        {CRUX_ACCESS_ERR_INVALID_ARGUMENT, "invalid name or role\n"},
        {CRUX_ACCESS_ERR_NO_RESOURCES, "account table full\n"},
        {CRUX_ACCESS_ERR_PASSWORD_REJECTED, "password not accepted\n"},
        {CRUX_ACCESS_ERR_DENIED, "permission denied\n"},
        {CRUX_ACCESS_ERR_BUSY, "busy, try again\n"},
        {CRUX_ACCESS_ERR_STORE, "could not save, a later boot may use either\n"},
        {CRUX_ACCESS_ERR_NOT_READY, "service unavailable\n"},
        {CRUX_ACCESS_ERR_LAST_ADMINISTRATOR, "command failed\n"},
    };
    static char expected[256];
    const crux_access_channel_t channels[] = {CRUX_ACCESS_CHANNEL_SERIAL, CRUX_ACCESS_CHANNEL_SSH};
    for (size_t channel = 0; channel < 2; ++channel) {
        for (size_t index = 0; index < sizeof(rows) / sizeof(rows[0]); ++index) {
            begin_manager();
            cli_fake_access.create_result = rows[index].result;
            CHECK(cli_test_session("account create bob viewer\nnew-pass-word\nnew-pass-word\n",
                                   true, channels[channel]) == CRUX_CLI_ERR_OUTPUT);
            /* The password is not echoed. The command line is. */
            snprintf(expected, sizeof(expected),
                     "> account create bob viewer\npassword: \nrepeat: \n%s> ", rows[index].line);
            CHECK_TEXT(cli_test_output(), expected);
            CHECK(cli_fake_access.create_calls == 1);
            CHECK_TEXT(cli_fake_access.last_user, "bob");
            CHECK_TEXT(cli_fake_access.last_role, "viewer");
            CHECK_TEXT(cli_fake_access.last_password, "new-pass-word");
            CHECK(cli_fake_access.last_length == 13);
            CHECK(!cli_test_contains(&cli_test_context, sizeof(cli_test_context), "pass-word"));
        }
    }

    /* The rule's text follows the fixed words when one is configured. */
    begin_manager();
    CHECK(crux_cli_set_password_rule("use 12 to 128 bytes") == CRUX_CLI_OK);
    cli_fake_access.create_result = CRUX_ACCESS_ERR_PASSWORD_REJECTED;
    CHECK(cli_test_session("account create bob viewer\nshort\nshort\n", false,
                           CRUX_ACCESS_CHANNEL_SERIAL) == CRUX_CLI_ERR_OUTPUT);
    CHECK(strstr(cli_test_output(), "password not accepted: use 12 to 128 bytes\n") != NULL);

    /* The session ended during the call. */
    begin_manager();
    cli_fake_access.create_result = CRUX_ACCESS_ERR_SESSION_INVALID;
    CHECK(cli_test_session("account create bob viewer\nnew-pass-word\nnew-pass-word\nhelp\n", false,
                           CRUX_ACCESS_CHANNEL_SERIAL) == CRUX_CLI_ERR_DENIED);
    CHECK_TEXT(cli_test_output(), "> password: repeat: session ended\n");
}

static void create_prompts(void)
{
    /* Entries that differ create nothing. */
    begin_manager();
    CHECK(cli_test_session("account create bob viewer\nnew-one-word\nnew-two-word\n", false,
                           CRUX_ACCESS_CHANNEL_SERIAL) == CRUX_CLI_ERR_OUTPUT);
    CHECK_TEXT(cli_test_output(), "> password: repeat: passwords differ\n> ");
    CHECK(cli_fake_access.create_calls == 0);
    CHECK(!cli_test_contains(&cli_test_context, sizeof(cli_test_context), "word"));
    /* A prefix is not the same entry. */
    begin_manager();
    CHECK(cli_test_session("account create bob viewer\nnew-pass-word\nnew-pass\n", false,
                           CRUX_ACCESS_CHANNEL_SERIAL) == CRUX_CLI_ERR_OUTPUT);
    CHECK(cli_fake_access.create_calls == 0);

    /* Ctrl-C at either prompt stops it with no call, and clears what was typed. */
    const char *const stops[] = {"account create bob viewer\nnew-pass\x03",
                                 "account create bob viewer\nnew-pass-word\n\x03"};
    for (size_t index = 0; index < 2; ++index) {
        begin_manager();
        CHECK(cli_test_session(stops[index], false, CRUX_ACCESS_CHANNEL_SERIAL) ==
              CRUX_CLI_ERR_OUTPUT);
        CHECK(cli_fake_access.create_calls == 0);
        CHECK(!cli_test_contains(&cli_test_context, sizeof(cli_test_context), "new-pass"));
    }

    /* An entry too long for any account is refused with no call. */
    static char line[512];
    memset(line, 'x', 200);
    memcpy(line + 200, "\n", 2);
    begin_manager();
    cli_fake_input(&cli_test_fake, "account create bob viewer\n");
    CHECK(cli_test_session(line, false, CRUX_ACCESS_CHANNEL_SERIAL) == CRUX_CLI_ERR_OUTPUT);
    CHECK(cli_fake_access.create_calls == 0);
    CHECK(strstr(cli_test_output(), "input too long\n") != NULL);

    /* exec has no prompts, so it refuses the command before asking anything. */
    begin_manager();
    int status = -1;
    CHECK(cli_test_exec("account create bob viewer", CRUX_ACCESS_CHANNEL_SSH, &status) ==
          CRUX_CLI_OK);
    CHECK(status == 2);
    CHECK_TEXT(cli_test_output(), "not available for exec\n");
    CHECK(cli_fake_access.create_calls == 0);

    /* A password is never an argument: a third argument is a usage error, with no prompt. */
    begin_manager();
    CHECK(cli_test_session("account create bob viewer new-pass-word\n", false,
                           CRUX_ACCESS_CHANNEL_SERIAL) == CRUX_CLI_ERR_OUTPUT);
    CHECK_TEXT(cli_test_output(), "> usage: account create: create an account with a role\n> ");
    CHECK(cli_fake_access.create_calls == 0);
}

/* --- account remove and account role --- */

static void remove_and_role_rows(void)
{
    static const struct {
        crux_access_result_t result;
        const char *remove_line;
        const char *role_line;
    } rows[] = {
        {CRUX_ACCESS_OK, "account removed\n", "role set\n"},
        {CRUX_ACCESS_ERR_NOT_FOUND, "no such account\n", "no such account\n"},
        {CRUX_ACCESS_ERR_LAST_ADMINISTRATOR, "last administrator, not changed\n",
         "last administrator, not changed\n"},
        {CRUX_ACCESS_ERR_INVALID_ARGUMENT, "invalid name\n", "invalid name or role\n"},
        {CRUX_ACCESS_ERR_DENIED, "permission denied\n", "permission denied\n"},
        {CRUX_ACCESS_ERR_STORE, "could not save, a later boot may use either\n",
         "could not save, a later boot may use either\n"},
        {CRUX_ACCESS_ERR_NOT_READY, "service unavailable\n", "service unavailable\n"},
        {CRUX_ACCESS_ERR_ALREADY_EXISTS, "command failed\n", "command failed\n"},
    };
    for (size_t index = 0; index < sizeof(rows) / sizeof(rows[0]); ++index) {
        int expected_status = rows[index].result == CRUX_ACCESS_OK ? 0 : 1;
        begin_manager();
        cli_fake_access.remove_result = rows[index].result;
        int status = -1;
        CHECK(cli_test_exec("account remove bob", CRUX_ACCESS_CHANNEL_SSH, &status) ==
              CRUX_CLI_OK);
        CHECK(status == expected_status);
        CHECK_TEXT(cli_test_output(), rows[index].remove_line);
        CHECK(cli_fake_access.remove_calls == 1);
        CHECK_TEXT(cli_fake_access.last_user, "bob");

        begin_manager();
        cli_fake_access.role_result = rows[index].result;
        CHECK(cli_test_exec("account role bob operator", CRUX_ACCESS_CHANNEL_SERIAL, &status) ==
              CRUX_CLI_OK);
        CHECK(status == expected_status);
        CHECK_TEXT(cli_test_output(), rows[index].role_line);
        CHECK(cli_fake_access.role_calls == 1);
        CHECK_TEXT(cli_fake_access.last_user, "bob");
        CHECK_TEXT(cli_fake_access.last_role, "operator");
    }

    /* Wrong counts are usage errors, with no call. */
    begin_manager();
    int status = -1;
    CHECK(cli_test_exec("account remove", CRUX_ACCESS_CHANNEL_SSH, &status) == CRUX_CLI_OK);
    CHECK(status == 2);
    CHECK_TEXT(cli_test_output(),
               "usage: account remove: remove an account and end its sessions\n");
    begin_manager();
    CHECK(cli_test_exec("account role bob", CRUX_ACCESS_CHANNEL_SSH, &status) == CRUX_CLI_OK);
    CHECK(status == 2);
    CHECK_TEXT(cli_test_output(), "usage: account role: set an account's role\n");
    CHECK(change_calls() == 0);

    /* The session ended during the call: no line of its own, and the session stops. */
    begin_manager();
    cli_fake_access.remove_result = CRUX_ACCESS_ERR_SESSION_INVALID;
    CHECK(cli_test_exec("account remove bob", CRUX_ACCESS_CHANNEL_SSH, &status) ==
          CRUX_CLI_ERR_DENIED);
    CHECK(status == 1);
}

/* --- account key --- */

static void key_lines_reach_access(void)
{
    static const struct {
        const char *line;
        size_t length;
        uint8_t last_byte;
    } good[] = {
        {"account key add bob ssh-ed25519 " ED25519_B64, ED25519_LENGTH, 0x11},
        {"account key add bob ssh-ed25519 " ED25519_B64 " bob@laptop", ED25519_LENGTH, 0x11},
        {"account key add bob ssh-ed25519 " ED25519_B64 " two words", ED25519_LENGTH, 0x11},
        {"account key add bob ssh-ed25519 " ED25519_B64 " \"quoted comment\"", ED25519_LENGTH,
         0x11},
        {"account key add bob ecdsa-sha2-nistp256 " ECDSA_B64, ECDSA_LENGTH, 0x22},
        /* The type is Access's to refuse, not the command line's. */
        {"account key add bob ssh-rsa " RSA_B64, RSA_LENGTH, 0x33},
    };
    for (size_t index = 0; index < sizeof(good) / sizeof(good[0]); ++index) {
        begin_manager();
        int status = -1;
        CHECK(cli_test_exec(good[index].line, CRUX_ACCESS_CHANNEL_SSH, &status) == CRUX_CLI_OK);
        CHECK(status == 0);
        CHECK_TEXT(cli_test_output(), "key added\n");
        CHECK(cli_fake_access.key_add_calls == 1);
        CHECK_TEXT(cli_fake_access.last_user, "bob");
        CHECK(cli_fake_access.last_key_length == good[index].length);
        CHECK(cli_fake_access.last_key[good[index].length - 1u] == good[index].last_byte);
        /* The blob starts with the length of its type name (RFC 4253 section 6.6). */
        CHECK(cli_fake_access.last_key[0] == 0 && cli_fake_access.last_key[1] == 0 &&
              cli_fake_access.last_key[2] == 0);
    }

    /* remove takes the same line, and the comment is not part of the key. */
    begin_manager();
    int status = -1;
    CHECK(cli_test_exec("account key remove bob ssh-ed25519 " ED25519_B64 " old@laptop",
                        CRUX_ACCESS_CHANNEL_SERIAL, &status) == CRUX_CLI_OK);
    CHECK(status == 0);
    CHECK_TEXT(cli_test_output(), "key removed\n");
    CHECK(cli_fake_access.key_remove_calls == 1);
    CHECK(cli_fake_access.last_key_length == ED25519_LENGTH);
    CHECK(cli_fake_access.last_key[ED25519_LENGTH - 1u] == 0x11);
}

static void bad_key_lines(void)
{
    static const char *const bad[] = {
        /* Not base64. */
        "account key add bob ssh-ed25519 AAAA!AAA",
        /* A length that is not a multiple of four. */
        "account key add bob ssh-ed25519 AAAAC3NzaC1lZDI1NTE5A",
        /* Padding inside the text. */
        "account key add bob ssh-ed25519 AA==AAAA",
        /* A nonzero pad bit. */
        ("account key add bob ecdsa-sha2-nistp256 " ECDSA_B64_PAD_BITS),
        /* The type in the line differs from the type in the key. */
        ("account key add bob ssh-ed25519 " ECDSA_B64),
        ("account key add bob ecdsa-sha2-nistp256 " ED25519_B64),
        /* A blob too short to hold its own type. */
        "account key add bob ssh-ed25519 AAAA",
        "account key add bob ssh-ed25519 AAAAC3Nz",
        /* Empty. */
        "account key add bob ssh-ed25519 \"\"",
    };
    for (size_t index = 0; index < sizeof(bad) / sizeof(bad[0]); ++index) {
        begin_manager();
        int status = -1;
        CHECK(cli_test_exec(bad[index], CRUX_ACCESS_CHANNEL_SSH, &status) == CRUX_CLI_OK);
        CHECK(status == 1);
        CHECK_TEXT(cli_test_output(), "invalid key line\n");
        CHECK(change_calls() == 0);
    }

    /* A key longer than any account can hold (192 bytes, 256 characters) is refused before
     * Access. */
    static char line[CRUX_CLI_LINE_MAX + 1];
    int written = snprintf(line, sizeof(line), "account key add bob ssh-ed25519 ");
    CHECK(written > 0);
    size_t at = (size_t)written;
    for (size_t group = 0; group < 65u; ++group) {
        memcpy(line + at, "AAAA", 4);
        at += 4u;
    }
    line[at] = '\0';
    begin_manager();
    int status = -1;
    CHECK(cli_test_exec(line, CRUX_ACCESS_CHANNEL_SSH, &status) == CRUX_CLI_OK);
    CHECK(status == 1);
    CHECK_TEXT(cli_test_output(), "invalid key line\n");
    CHECK(change_calls() == 0);

    /* Anything but add or remove, and too few words, are usage errors. */
    static const char *const usage[] = {
        ("account key list bob ssh-ed25519 " ED25519_B64),
        "account key add bob ssh-ed25519",
        "account key add bob",
        "account key",
    };
    for (size_t index = 0; index < sizeof(usage) / sizeof(usage[0]); ++index) {
        begin_manager();
        CHECK(cli_test_exec(usage[index], CRUX_ACCESS_CHANNEL_SSH, &status) == CRUX_CLI_OK);
        CHECK(status == 2);
        CHECK_TEXT(cli_test_output(), "usage: account key: add or remove an SSH public key\n");
        CHECK(change_calls() == 0);
    }
}

static void key_rows(void)
{
    static const struct {
        crux_access_result_t result;
        const char *add_line;
        const char *remove_line;
    } rows[] = {
        {CRUX_ACCESS_OK, "key added\n", "key removed\n"},
        {CRUX_ACCESS_ERR_NOT_FOUND, "no such account\n", "no such account or key\n"},
        {CRUX_ACCESS_ERR_ALREADY_EXISTS, "key already added\n", "command failed\n"},
        {CRUX_ACCESS_ERR_NO_RESOURCES, "key table full\n", "command failed\n"},
        {CRUX_ACCESS_ERR_INVALID_ARGUMENT, "invalid name or key\n", "invalid name or key\n"},
        {CRUX_ACCESS_ERR_DENIED, "permission denied\n", "permission denied\n"},
        {CRUX_ACCESS_ERR_STORE, "could not save, a later boot may use either\n",
         "could not save, a later boot may use either\n"},
        {CRUX_ACCESS_ERR_NOT_READY, "service unavailable\n", "service unavailable\n"},
    };
    for (size_t index = 0; index < sizeof(rows) / sizeof(rows[0]); ++index) {
        int expected_status = rows[index].result == CRUX_ACCESS_OK ? 0 : 1;
        int status = -1;
        begin_manager();
        cli_fake_access.key_add_result = rows[index].result;
        CHECK(cli_test_exec("account key add bob ssh-ed25519 " ED25519_B64,
                            CRUX_ACCESS_CHANNEL_SSH, &status) == CRUX_CLI_OK);
        CHECK(status == expected_status);
        CHECK_TEXT(cli_test_output(), rows[index].add_line);
        begin_manager();
        cli_fake_access.key_remove_result = rows[index].result;
        CHECK(cli_test_exec("account key remove bob ssh-ed25519 " ED25519_B64,
                            CRUX_ACCESS_CHANNEL_SERIAL, &status) == CRUX_CLI_OK);
        CHECK(status == expected_status);
        CHECK_TEXT(cli_test_output(), rows[index].remove_line);
    }
}

/* --- Nothing secret in events or output --- */

static void secrets_stay_out(void)
{
    begin_manager();
    cli_fake_input(&cli_test_fake,
                   "account create bob viewer\nhunter2-pass-word\nhunter2-pass-word\n");
    cli_fake_input(&cli_test_fake, "account create bob viewer\nhunter2-pass-word\nhunter2-other\n");
    cli_fake_input(&cli_test_fake, "account key add bob ssh-ed25519 " ED25519_B64 "\n");
    cli_fake_input(&cli_test_fake, "account key add bob ssh-ed25519 AAAA!AAA\n");
    cli_fake_input(&cli_test_fake, "account key frobnicate bob ssh-ed25519 " ED25519_B64 "\n");
    cli_fake_input(&cli_test_fake, "no-such ssh-ed25519 " ED25519_B64 "\n");
    CHECK(cli_test_session_scripted(false, CRUX_ACCESS_CHANNEL_SSH) == CRUX_CLI_ERR_OUTPUT);
    /* With no echo, the output holds no password and no key. */
    CHECK(!cli_test_contains(cli_test_fake.output, cli_test_fake.output_length, "hunter2"));
    CHECK(!cli_test_contains(cli_test_fake.output, cli_test_fake.output_length, "AAAAC3Nz"));
    CHECK(!cli_test_contains(cli_test_fake.output, cli_test_fake.output_length, "AAAA!AAA"));
    /* The unknown line left an event, which names no part of the line. */
    CHECK(cli_fake_event_count() >= 1);
    for (size_t index = 0; index < cli_fake_event_count(); ++index) {
        const crux_cli_event_t *event = cli_fake_event(index);
        CHECK(!cli_test_contains(event, sizeof(*event), "hunter2"));
        CHECK(!cli_test_contains(event, sizeof(*event), "AAAA"));
    }
    CHECK(!cli_test_contains(&cli_test_context, sizeof(cli_test_context), "hunter2"));
}

void cli_accounts_suite(void)
{
    hidden_without_permission();
    create_rows();
    create_prompts();
    remove_and_role_rows();
    key_lines_reach_access();
    bad_key_lines();
    key_rows();
    secrets_stay_out();
}
