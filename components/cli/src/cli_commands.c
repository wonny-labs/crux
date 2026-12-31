/* SPDX-License-Identifier: Apache-2.0 */
/* The commands every registry holds. Each uses only crux_access. The rest of the reference table,
 * such as status and config, arrives with the services they call. */
#include "cli_internal.h"

#include <string.h>

#define BOTH_CHANNELS (CRUX_CLI_CHANNEL_SERIAL | CRUX_CLI_CHANNEL_SSH)

static crux_cli_result_t write_text(crux_cli_call_t *call, const char *text)
{
    return crux_cli_write(call, text, strlen(text));
}

static crux_cli_result_t write_summary(crux_cli_call_t *call, const crux_cli_command_t *command)
{
    crux_cli_result_t result = write_text(call, command->name);
    if (result == CRUX_CLI_OK) {
        result = write_text(call, " - ");
    }
    if (result == CRUX_CLI_OK) {
        result = write_text(call, command->summary);
    }
    return result == CRUX_CLI_OK ? write_text(call, "\n") : result;
}

/* Uses the quiet probe, so filtering the list leaves no denial events, and rule L3 for a name. */
static crux_cli_result_t run_help(crux_cli_call_t *call, size_t argc, const char *const *argv,
                                  void *context)
{
    (void)context;
    if (argc > 0) {
        size_t words = 0;
        const crux_cli_command_t *command = crux_cli_registry_find(argv, argc, &words);
        if (command == NULL || words != argc || !crux_cli_command_visible(call, command)) {
            return crux_cli_call_report(call, CRUX_CLI_TEXT_UNKNOWN, CRUX_CLI_EXIT_UNKNOWN);
        }
        return write_summary(call, command);
    }
    const crux_cli_command_t *command;
    for (size_t index = 0; (command = crux_cli_registry_at(index)) != NULL; ++index) {
        if (crux_cli_command_visible(call, command)) {
            crux_cli_result_t result = write_summary(call, command);
            if (result != CRUX_CLI_OK) {
                return result;
            }
        }
    }
    return CRUX_CLI_OK;
}

/* Ends the run. The caller ends the session, as it does for any other way out. */
static crux_cli_result_t run_logout(crux_cli_call_t *call, size_t argc, const char *const *argv,
                                    void *context)
{
    (void)argc;
    (void)argv;
    (void)context;
    call->logout_requested = true;
    return CRUX_CLI_OK;
}

static crux_cli_result_t report_change(crux_cli_call_t *call, crux_access_result_t answer)
{
    switch (answer) {
    case CRUX_ACCESS_OK:
        return crux_cli_call_report(call, "password changed\n", CRUX_CLI_EXIT_OK);
    case CRUX_ACCESS_ERR_BUSY:
        return crux_cli_call_report(call, CRUX_CLI_TEXT_BUSY, CRUX_CLI_EXIT_FAILED);
    case CRUX_ACCESS_ERR_PASSWORD_REJECTED:
        if (crux_cli_send_password_rejected(call->io, call->session) != CRUX_CLI_OK) {
            call->output_failed = true;
        }
        return crux_cli_call_report(call, NULL, CRUX_CLI_EXIT_FAILED);
    case CRUX_ACCESS_ERR_STORE:
        return crux_cli_call_report(call, CRUX_CLI_TEXT_STORE, CRUX_CLI_EXIT_FAILED);
    case CRUX_ACCESS_ERR_NOT_READY:
        return crux_cli_call_report(call, CRUX_CLI_TEXT_UNAVAILABLE, CRUX_CLI_EXIT_FAILED);
    case CRUX_ACCESS_ERR_SESSION_INVALID:
        call->session_lost = true;
        return crux_cli_call_report(call, NULL, CRUX_CLI_EXIT_FAILED);
    default:
        return crux_cli_call_report(call, "password not changed\n", CRUX_CLI_EXIT_FAILED);
    }
}

/* The account service checks ownership, and it works during a forced change. */
static crux_cli_result_t run_passwd(crux_cli_call_t *call, size_t argc, const char *const *argv,
                                    void *context)
{
    (void)argc;
    (void)argv;
    (void)context;
    char *current = call->context->reserved.secret[0];
    char *fresh = call->context->reserved.secret[1];
    char *repeat = call->context->reserved.secret[2];
    const size_t size = sizeof(call->context->reserved.secret[0]);
    size_t current_length = 0;
    size_t fresh_length = 0;
    size_t repeat_length = 0;

    crux_cli_result_t result =
        crux_cli_read_secret(call, "current password: ", current, size, &current_length);
    if (result == CRUX_CLI_OK) {
        result = crux_cli_read_secret(call, "new password: ", fresh, size, &fresh_length);
    }
    if (result == CRUX_CLI_OK) {
        result = crux_cli_read_secret(call, "repeat: ", repeat, size, &repeat_length);
    }
    if (result == CRUX_CLI_OK) {
        if (fresh_length != repeat_length || memcmp(fresh, repeat, fresh_length) != 0) {
            result = crux_cli_call_report(call, CRUX_CLI_TEXT_DIFFER, CRUX_CLI_EXIT_FAILED);
        } else {
            uint32_t retry_after_ms = 0;
            crux_access_result_t answer = crux_access_account_change_password(
                call->session, current, current_length, fresh, fresh_length, &retry_after_ms);
            crux_cli_secure_zero(call->context->reserved.secret,
                                 sizeof(call->context->reserved.secret));
            if (answer == CRUX_ACCESS_ERR_RETRY_LATER &&
                crux_cli_send_retry(call->io, call->session, retry_after_ms) != CRUX_CLI_OK) {
                call->output_failed = true;
            }
            result = answer == CRUX_ACCESS_ERR_RETRY_LATER
                         ? crux_cli_call_report(call, NULL, CRUX_CLI_EXIT_FAILED)
                         : report_change(call, answer);
        }
    }
    crux_cli_secure_zero(call->context->reserved.secret, sizeof(call->context->reserved.secret));
    return result;
}

static crux_cli_result_t write_account(crux_cli_call_t *call,
                                       const crux_access_account_info_t *account)
{
    char number[11];
    uint32_t keys = account->key_count > UINT32_MAX ? UINT32_MAX : (uint32_t)account->key_count;
    (void)crux_cli_format_decimal(number, keys);
    const char *const parts[] = {account->user,
                                 " ",
                                 account->role,
                                 account->enabled ? " enabled" : " disabled",
                                 account->must_change_password ? " must-change keys=" : " keys=",
                                 number,
                                 "\n"};
    for (size_t index = 0; index < sizeof(parts) / sizeof(parts[0]); ++index) {
        crux_cli_result_t result = write_text(call, parts[index]);
        if (result != CRUX_CLI_OK) {
            return result;
        }
    }
    return CRUX_CLI_OK;
}

static crux_cli_result_t run_account_list(crux_cli_call_t *call, size_t argc,
                                          const char *const *argv, void *context)
{
    (void)argc;
    (void)argv;
    (void)context;
    crux_access_account_info_t accounts[CRUX_CLI_ACCOUNT_LIST_MAX];
    size_t count = 0;
    crux_access_result_t answer =
        crux_access_account_list(call->session, accounts, CRUX_CLI_ACCOUNT_LIST_MAX, &count);
    switch (answer) {
    case CRUX_ACCESS_OK:
        break;
    case CRUX_ACCESS_ERR_DENIED:
        return CRUX_CLI_ERR_DENIED;
    case CRUX_ACCESS_ERR_SESSION_INVALID:
        call->session_lost = true;
        return CRUX_CLI_ERR_FAILED;
    default:
        return CRUX_CLI_ERR_NOT_READY;
    }
    size_t shown = count < CRUX_CLI_ACCOUNT_LIST_MAX ? count : CRUX_CLI_ACCOUNT_LIST_MAX;
    for (size_t index = 0; index < shown; ++index) {
        crux_cli_result_t result = write_account(call, &accounts[index]);
        if (result != CRUX_CLI_OK) {
            return result;
        }
    }
    if (count > shown) {
        char number[11];
        (void)crux_cli_format_decimal(number, (uint32_t)(count - shown));
        crux_cli_result_t result = write_text(call, "and ");
        if (result == CRUX_CLI_OK) {
            result = write_text(call, number);
        }
        return result == CRUX_CLI_OK ? write_text(call, " more\n") : result;
    }
    return CRUX_CLI_OK;
}

/* --- Account changes. Each maps to one Access call, and Access decides everything: permission,
 * ownership, the last administrator and limits. Each answer has one fixed line. --- */

typedef struct {
    crux_access_result_t answer;
    const char *text;
} answer_text_t;

#define ANSWERS(table) (table), (sizeof(table) / sizeof((table)[0]))

static crux_cli_result_t report_answer(crux_cli_call_t *call, crux_access_result_t answer,
                                       const answer_text_t *texts, size_t count)
{
    for (size_t index = 0; index < count; ++index) {
        if (texts[index].answer == answer) {
            return crux_cli_call_report(call, texts[index].text,
                                        answer == CRUX_ACCESS_OK ? CRUX_CLI_EXIT_OK
                                                                 : CRUX_CLI_EXIT_FAILED);
        }
    }
    switch (answer) {
    case CRUX_ACCESS_ERR_DENIED:
        return crux_cli_call_report(call, CRUX_CLI_TEXT_DENIED, CRUX_CLI_EXIT_FAILED);
    case CRUX_ACCESS_ERR_BUSY:
        return crux_cli_call_report(call, CRUX_CLI_TEXT_BUSY, CRUX_CLI_EXIT_FAILED);
    case CRUX_ACCESS_ERR_STORE:
        return crux_cli_call_report(call, CRUX_CLI_TEXT_STORE, CRUX_CLI_EXIT_FAILED);
    case CRUX_ACCESS_ERR_NOT_READY:
        return crux_cli_call_report(call, CRUX_CLI_TEXT_UNAVAILABLE, CRUX_CLI_EXIT_FAILED);
    case CRUX_ACCESS_ERR_PASSWORD_REJECTED:
        if (crux_cli_send_password_rejected(call->io, call->session) != CRUX_CLI_OK) {
            call->output_failed = true;
        }
        return crux_cli_call_report(call, NULL, CRUX_CLI_EXIT_FAILED);
    case CRUX_ACCESS_ERR_SESSION_INVALID:
        call->session_lost = true;
        return crux_cli_call_report(call, NULL, CRUX_CLI_EXIT_FAILED);
    default:
        return crux_cli_call_report(call, CRUX_CLI_TEXT_FAILED, CRUX_CLI_EXIT_FAILED);
    }
}

static const answer_text_t create_answers[] = {
    {CRUX_ACCESS_OK, "account created\n"},
    {CRUX_ACCESS_ERR_ALREADY_EXISTS, "account exists\n"},
    {CRUX_ACCESS_ERR_INVALID_ARGUMENT, "invalid name or role\n"},
    {CRUX_ACCESS_ERR_NO_RESOURCES, "account table full\n"},
};

/* Asks for a new password twice, as passwd asks, into the first two of the context's secret
 * buffers. True when both entries match. Otherwise *result is the handler's answer. The caller
 * clears the buffers on every path. */
static bool ask_new_password(crux_cli_call_t *call, const char *prompt, size_t *length,
                             crux_cli_result_t *result)
{
    char *fresh = call->context->reserved.secret[0];
    char *repeat = call->context->reserved.secret[1];
    const size_t size = sizeof(call->context->reserved.secret[0]);
    size_t repeat_length = 0;

    *result = crux_cli_read_secret(call, prompt, fresh, size, length);
    if (*result == CRUX_CLI_OK) {
        *result = crux_cli_read_secret(call, "repeat: ", repeat, size, &repeat_length);
    }
    if (*result != CRUX_CLI_OK) {
        return false;
    }
    if (*length != repeat_length || memcmp(fresh, repeat, repeat_length) != 0) {
        *result = crux_cli_call_report(call, CRUX_CLI_TEXT_DIFFER, CRUX_CLI_EXIT_FAILED);
        return false;
    }
    return true;
}

/* account create <user> <role>. The password is never an argument. */
static crux_cli_result_t run_account_create(crux_cli_call_t *call, size_t argc,
                                            const char *const *argv, void *context)
{
    (void)argc;
    (void)context;
    size_t length = 0;
    crux_cli_result_t result = CRUX_CLI_OK;
    if (ask_new_password(call, "password: ", &length, &result)) {
        crux_access_result_t answer = crux_access_account_create(
            call->session, argv[0], argv[1], call->context->reserved.secret[0], length);
        crux_cli_secure_zero(call->context->reserved.secret,
                             sizeof(call->context->reserved.secret));
        result = report_answer(call, answer, ANSWERS(create_answers));
    }
    crux_cli_secure_zero(call->context->reserved.secret, sizeof(call->context->reserved.secret));
    return result;
}

static const answer_text_t password_answers[] = {
    {CRUX_ACCESS_OK, "password set\n"},
    {CRUX_ACCESS_ERR_NOT_FOUND, "no such account\n"},
    {CRUX_ACCESS_ERR_INVALID_ARGUMENT, "invalid name\n"},
};

/* account password <user>. The password is never an argument. Access ends the account's sessions,
 * the caller's own included, and makes the user change the password at the next login. */
static crux_cli_result_t run_account_password(crux_cli_call_t *call, size_t argc,
                                              const char *const *argv, void *context)
{
    (void)argc;
    (void)context;
    size_t length = 0;
    crux_cli_result_t result = CRUX_CLI_OK;
    if (ask_new_password(call, "new password: ", &length, &result)) {
        crux_access_result_t answer = crux_access_account_reset_password(
            call->session, argv[0], call->context->reserved.secret[0], length);
        crux_cli_secure_zero(call->context->reserved.secret,
                             sizeof(call->context->reserved.secret));
        result = report_answer(call, answer, ANSWERS(password_answers));
    }
    crux_cli_secure_zero(call->context->reserved.secret, sizeof(call->context->reserved.secret));
    return result;
}

static const answer_text_t remove_answers[] = {
    {CRUX_ACCESS_OK, "account removed\n"},
    {CRUX_ACCESS_ERR_NOT_FOUND, "no such account\n"},
    {CRUX_ACCESS_ERR_LAST_ADMINISTRATOR, "last administrator, not changed\n"},
    {CRUX_ACCESS_ERR_INVALID_ARGUMENT, "invalid name\n"},
};

/* account remove <user>. Access ends the account's sessions, the caller's own included. */
static crux_cli_result_t run_account_remove(crux_cli_call_t *call, size_t argc,
                                            const char *const *argv, void *context)
{
    (void)argc;
    (void)context;
    return report_answer(call, crux_access_account_remove(call->session, argv[0]),
                         ANSWERS(remove_answers));
}

static const answer_text_t role_answers[] = {
    {CRUX_ACCESS_OK, "role set\n"},
    {CRUX_ACCESS_ERR_NOT_FOUND, "no such account\n"},
    {CRUX_ACCESS_ERR_LAST_ADMINISTRATOR, "last administrator, not changed\n"},
    {CRUX_ACCESS_ERR_INVALID_ARGUMENT, "invalid name or role\n"},
};

/* account role <user> <role>. */
static crux_cli_result_t run_account_role(crux_cli_call_t *call, size_t argc,
                                          const char *const *argv, void *context)
{
    (void)argc;
    (void)context;
    return report_answer(call, crux_access_account_set_role(call->session, argv[0], argv[1]),
                         ANSWERS(role_answers));
}

#if CRUX_CLI_TOKENS_MAX >= CRUX_CLI_KEY_TOKENS_MIN

static int base64_value(char letter)
{
    if (letter >= 'A' && letter <= 'Z') {
        return letter - 'A';
    }
    if (letter >= 'a' && letter <= 'z') {
        return letter - 'a' + 26;
    }
    if (letter >= '0' && letter <= '9') {
        return letter - '0' + 52;
    }
    if (letter == '+') {
        return 62;
    }
    return letter == '/' ? 63 : -1;
}

/* Base64 as RFC 4648 section 4 defines it, strictly: whole groups of four, no other characters,
 * padding only at the end, and zero pad bits (section 3.5), so that one key has one spelling. */
static bool base64_decode(const char *text, uint8_t *output, size_t capacity, size_t *length)
{
    size_t text_length = strlen(text);
    if (text_length == 0 || text_length % 4u != 0) {
        return false;
    }
    size_t written = 0;
    for (size_t at = 0; at < text_length; at += 4u) {
        bool last = at + 4u == text_length;
        uint32_t values[4] = {0, 0, 0, 0};
        size_t padding = 0;
        for (size_t index = 0; index < 4u; ++index) {
            char letter = text[at + index];
            if (letter == '=' && last && index >= 2u) {
                padding += 1;
                continue;
            }
            int value = base64_value(letter);
            if (value < 0 || padding > 0) {
                return false;
            }
            values[index] = (uint32_t)value;
        }
        if ((padding == 1 && (values[2] & 0x3u) != 0) ||
            (padding == 2 && (values[1] & 0xFu) != 0)) {
            return false;
        }
        uint32_t group = (values[0] << 18) | (values[1] << 12) | (values[2] << 6) | values[3];
        size_t bytes = 3u - padding;
        if (bytes > capacity - written) {
            return false;
        }
        for (size_t index = 0; index < bytes; ++index) {
            output[written + index] = (uint8_t)(group >> (16u - 8u * index));
        }
        written += bytes;
    }
    *length = written;
    return true;
}

/* An OpenSSH public key line, without options: the key type, then the key blob in base64. The blob
 * starts with its own type name as an SSH string (RFC 4253 section 6.6), which must be the same
 * word and not empty (RFC 4251 section 6). Which types are accepted, and the form of the rest, is
 * Access's decision. words holds the type and the base64 text. */
static bool key_line_decode(const char *const *words, uint8_t *blob, size_t capacity,
                            size_t *length)
{
    const char *type = words[0];
    if (!base64_decode(words[1], blob, capacity, length) || *length < 4u) {
        return false;
    }
    size_t name_length = ((size_t)blob[0] << 24) | ((size_t)blob[1] << 16) |
                         ((size_t)blob[2] << 8) | (size_t)blob[3];
    return name_length > 0u && name_length <= *length - 4u && name_length == strlen(type) &&
           memcmp(blob + 4, type, name_length) == 0;
}

static const answer_text_t key_add_answers[] = {
    {CRUX_ACCESS_OK, "key added\n"},
    {CRUX_ACCESS_ERR_NOT_FOUND, "no such account\n"},
    {CRUX_ACCESS_ERR_ALREADY_EXISTS, "key already added\n"},
    {CRUX_ACCESS_ERR_NO_RESOURCES, "key table full\n"},
    {CRUX_ACCESS_ERR_INVALID_ARGUMENT, "invalid name or key\n"},
};

static const answer_text_t key_remove_answers[] = {
    {CRUX_ACCESS_OK, "key removed\n"},
    {CRUX_ACCESS_ERR_NOT_FOUND, "no such account or key\n"},
    {CRUX_ACCESS_ERR_INVALID_ARGUMENT, "invalid name or key\n"},
};

/* account key add|remove <user> <type> <base64> [comment]. The comment is not part of the key and
 * is ignored. A key is removed by its own line, because Access lists no keys to refer to. */
static crux_cli_result_t run_account_key(crux_cli_call_t *call, size_t argc,
                                         const char *const *argv, void *context)
{
    (void)argc;
    (void)context;
    bool add = strcmp(argv[0], "add") == 0;
    if (!add && strcmp(argv[0], "remove") != 0) {
        return CRUX_CLI_ERR_USAGE;
    }
    uint8_t blob[CRUX_CLI_KEY_BLOB_MAX];
    size_t length = 0;
    if (!key_line_decode(argv + 2, blob, sizeof(blob), &length)) {
        return crux_cli_call_report(call, "invalid key line\n", CRUX_CLI_EXIT_FAILED);
    }
    if (add) {
        return report_answer(call,
                             crux_access_account_add_key(call->session, argv[1], blob, length),
                             ANSWERS(key_add_answers));
    }
    return report_answer(call, crux_access_account_remove_key(call->session, argv[1], blob, length),
                         ANSWERS(key_remove_answers));
}

/* add, the user, the type and the key, and as many comment words as the token limit leaves. */
#define ACCOUNT_KEY_MAX_ARGS (CRUX_CLI_TOKENS_MAX - 2 > 255 ? 255 : CRUX_CLI_TOKENS_MAX - 2)

#endif

const crux_cli_command_t crux_cli_builtin_commands[] = {
    CRUX_CLI_COMMAND("help", "list commands, or describe one", CRUX_CLI_SESSION_ONLY, 0, 2,
                     BOTH_CHANNELS | CRUX_CLI_FLAG_FORCED_CHANGE_OK, run_help, NULL),
    CRUX_CLI_COMMAND("logout", "end this session", CRUX_CLI_SESSION_ONLY, 0, 0,
                     BOTH_CHANNELS | CRUX_CLI_FLAG_FORCED_CHANGE_OK, run_logout, NULL),
    CRUX_CLI_COMMAND("passwd", "change your password", CRUX_CLI_SESSION_ONLY, 0, 0,
                     BOTH_CHANNELS | CRUX_CLI_FLAG_INTERACTIVE | CRUX_CLI_FLAG_FORCED_CHANGE_OK,
                     run_passwd, NULL),
    CRUX_CLI_COMMAND("account list", "list accounts",
                     CRUX_CLI_PERMISSION(CRUX_ACCESS_PERMISSION_MANAGE), 0, 0, BOTH_CHANNELS,
                     run_account_list, NULL),
    CRUX_CLI_COMMAND("account create", "create an account with a role",
                     CRUX_CLI_PERMISSION(CRUX_ACCESS_PERMISSION_MANAGE), 2, 2,
                     BOTH_CHANNELS | CRUX_CLI_FLAG_INTERACTIVE, run_account_create, NULL),
    CRUX_CLI_COMMAND("account remove", "remove an account and end its sessions",
                     CRUX_CLI_PERMISSION(CRUX_ACCESS_PERMISSION_MANAGE), 1, 1, BOTH_CHANNELS,
                     run_account_remove, NULL),
    CRUX_CLI_COMMAND("account role", "set an account's role",
                     CRUX_CLI_PERMISSION(CRUX_ACCESS_PERMISSION_MANAGE), 2, 2, BOTH_CHANNELS,
                     run_account_role, NULL),
    CRUX_CLI_COMMAND("account password", "set a user's password and end their sessions",
                     CRUX_CLI_PERMISSION(CRUX_ACCESS_PERMISSION_MANAGE), 1, 1,
                     BOTH_CHANNELS | CRUX_CLI_FLAG_INTERACTIVE, run_account_password, NULL),
#if CRUX_CLI_TOKENS_MAX >= CRUX_CLI_KEY_TOKENS_MIN
    CRUX_CLI_COMMAND("account key", "add or remove an SSH public key",
                     CRUX_CLI_PERMISSION(CRUX_ACCESS_PERMISSION_MANAGE), 4, ACCOUNT_KEY_MAX_ARGS,
                     BOTH_CHANNELS, run_account_key, NULL),
#endif
};

const size_t crux_cli_builtin_command_count =
    sizeof(crux_cli_builtin_commands) / sizeof(crux_cli_builtin_commands[0]);

bool crux_cli_command_visible(const crux_cli_call_t *call, const crux_cli_command_t *command)
{
    unsigned channel = call->channel == CRUX_ACCESS_CHANNEL_SERIAL ? CRUX_CLI_CHANNEL_SERIAL
                                                                   : CRUX_CLI_CHANNEL_SSH;
    if ((command->flags & channel) == 0) {
        return false;
    }
    bool required = true;
    if (crux_access_session_must_change_password(call->session, &required) != CRUX_ACCESS_OK ||
        (required && (command->flags & CRUX_CLI_FLAG_FORCED_CHANGE_OK) == 0)) {
        return false;
    }
    if (command->access_class != CRUX_CLI_ACCESS_PERMISSION) {
        return true;
    }
    bool permitted = false;
    return crux_access_permitted(call->session, command->permission, &permitted) ==
               CRUX_ACCESS_OK &&
           permitted;
}
