/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The update commands. Each checks its permission before it calls the agent, because the agent
 * checks none; the registry has already hidden the command from a session without it. `update
 * apply` reads the image through update_agent_file_source.c with the caller's session, so the File
 * service applies the area's own read permission too. Nothing here resets the device.
 */
#include "update_agent_commands.h"
#include "update_agent_file_source.h"
#include "update_agent_management_port.h"

#include <crux/access.h>
#include <crux/update_agent.h>
#include <crux/update_agent_cli.h>

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#define TEXT_NOT_READY "update agent not ready\n"
#define TEXT_BUSY "busy: an update command is running, try again\n"

static crux_cli_result_t say(crux_cli_call_t *call, const char *text)
{
    return crux_cli_write(call, text, strlen(text));
}

/* Says @p text, then reports a failed command: exit status 1, and the registry's own line. */
static crux_cli_result_t fail(crux_cli_call_t *call, const char *text)
{
    crux_cli_result_t result = say(call, text);
    return result == CRUX_CLI_OK ? CRUX_CLI_ERR_FAILED : result;
}

static bool allowed(crux_cli_call_t *call, const char *permission)
{
    return crux_access_check(crux_cli_session(call), permission) == CRUX_ACCESS_OK;
}

/*
 * Copies who runs the command from its session, right after the permission check and before the
 * file or the agent is used, so that a session that ends while the command runs still leaves a
 * named record. A session that has already ended leaves it empty.
 */
static void actor_of(crux_cli_call_t *call, crux_update_management_actor_t *actor)
{
    crux_access_session_t session = crux_cli_session(call);
    memset(actor, 0, sizeof(*actor));
    if (crux_access_session_origin(session, &actor->channel, actor->address,
                                   &actor->address_length) != CRUX_ACCESS_OK) {
        actor->channel = 0;
        actor->address_length = 0;
    }
    if (crux_access_session_user(session, actor->user, sizeof(actor->user)) != CRUX_ACCESS_OK) {
        actor->user[0] = '\0';
    }
}

/* ---- the console thread ---------------------------------------------------------------------- */

/* The channel value of a serial session, as crux_access_session_origin() documents it. */
#define CHANNEL_SERIAL 1u

/* One serial console exists, so one flag is enough, and only its own command writes it. */
static atomic_bool console_in_agent;

bool crux_update_management_on_console(void)
{
    return atomic_load_explicit(&console_in_agent, memory_order_relaxed);
}

/* Around each call of the agent that reports progress. */
static void agent_call_starts(const crux_update_management_actor_t *actor)
{
    if (actor->channel == CHANNEL_SERIAL) {
        atomic_store_explicit(&console_in_agent, true, memory_order_relaxed);
    }
}

static void agent_call_ended(const crux_update_management_actor_t *actor)
{
    if (actor->channel == CHANNEL_SERIAL) {
        atomic_store_explicit(&console_in_agent, false, memory_order_relaxed);
    }
}

/* ---- update apply ---------------------------------------------------------------------------- */

/* The words of a refusal or failure of crux_update_begin(). @p failed: after_checks(). */
static const char *begin_text(crux_update_result_t result, bool failed)
{
    switch (result) {
    case CRUX_UPDATE_ERR_NOT_READY:
        return TEXT_NOT_READY;
    case CRUX_UPDATE_ERR_BUSY:
        return "busy: an update command is running, or a test boot is already requested\n";
    case CRUX_UPDATE_ERR_NOT_CONFIRMED:
        return "refused: the running image is on trial, confirm it first\n";
    case CRUX_UPDATE_ERR_STATE:
        return "refused: not allowed in the current update state\n";
    case CRUX_UPDATE_ERR_SOURCE:
        return failed ? "failed: the file could not be read while staging\n"
                      : "refused: the file could not be read\n";
    case CRUX_UPDATE_ERR_FORMAT:
        return "refused: not an image in the expected format\n";
    case CRUX_UPDATE_ERR_LOAD_ADDRESS:
        return "refused: the image is not built for this load address\n";
    case CRUX_UPDATE_ERR_LENGTH:
        return "refused: the image length does not match the file size\n";
    case CRUX_UPDATE_ERR_TOO_LARGE:
        return "refused: the image does not fit the staging slot\n";
    case CRUX_UPDATE_ERR_NOT_NEWER:
        return "refused: the image is not newer than the running one\n";
    case CRUX_UPDATE_ERR_HASH:
        return "refused: the image hash does not match\n";
    case CRUX_UPDATE_ERR_SIGNATURE:
        return "refused: the signature is missing or not from a trusted key\n";
    case CRUX_UPDATE_ERR_COUNTER:
        return "refused: the image's security counter is missing or too low\n";
    case CRUX_UPDATE_ERR_COUNTER_IO:
        return failed ? "failed: the stored security counter minimum could not be written\n"
                      : "refused: the stored security counter minimum could not be used\n";
    case CRUX_UPDATE_ERR_RECORD:
        return "failed: the attempt record could not be stored\n";
    case CRUX_UPDATE_ERR_ERASE:
        return "failed: the staging slot could not be erased\n";
    case CRUX_UPDATE_ERR_WRITE:
        return "failed: the staging slot could not be written\n";
    case CRUX_UPDATE_ERR_VERIFY:
        return "failed: the staged copy does not match the checked image\n";
    case CRUX_UPDATE_ERR_REQUEST:
        return "failed: the test boot could not be requested\n";
    case CRUX_UPDATE_ERR_CANCELLED:
        return "cancelled: the attempt stopped before the test boot\n";
    default:
        return failed ? "failed: the update agent stopped the attempt\n"
                      : "refused: the update agent refused the image\n";
    }
}

/*
 * Whether a source or store error of crux_update_begin() came after every check passed. It is
 * decided by what the file source saw in this call, never by the agent's state afterwards, which
 * may have been FAILED before the call or changed by another session since. A source error is a
 * failure when a read of the write pass failed. A store error is a failure when the check pass read
 * the whole file, because before that the agent refuses before it reads the file at all.
 */
static bool after_checks(crux_update_result_t result, const update_file_source_t *file)
{
    switch (result) {
    case CRUX_UPDATE_ERR_SOURCE:
        return update_file_source_write_failed(file);
    case CRUX_UPDATE_ERR_COUNTER_IO:
        return update_file_source_checked(file);
    default:
        return false;
    }
}

/* A refusal leaves the slot and the record as they were; a failure came after the checks. Source
 * and store errors can be either, as after_checks() decides. */
static crux_update_management_event_t begin_event(crux_update_result_t result, bool failed)
{
    switch (result) {
    case CRUX_UPDATE_OK:
        return CRUX_UPDATE_MANAGEMENT_EVENT_REQUESTED;
    case CRUX_UPDATE_ERR_RECORD:
    case CRUX_UPDATE_ERR_ERASE:
    case CRUX_UPDATE_ERR_WRITE:
    case CRUX_UPDATE_ERR_VERIFY:
    case CRUX_UPDATE_ERR_REQUEST:
    case CRUX_UPDATE_ERR_CANCELLED:
        return CRUX_UPDATE_MANAGEMENT_EVENT_FAILED;
    case CRUX_UPDATE_ERR_SOURCE:
    case CRUX_UPDATE_ERR_COUNTER_IO:
        return failed ? CRUX_UPDATE_MANAGEMENT_EVENT_FAILED : CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED;
    default:
        return CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED;
    }
}

/* Words for a file that the File service would not open. NULL: access refused the session. */
static const char *open_text(crux_file_service_result_t result)
{
    switch (result) {
    case CRUX_FILE_SERVICE_ERR_NOT_FOUND:
    case CRUX_FILE_SERVICE_ERR_DENIED:
        /* One text for both, so that the answer does not tell what exists. */
        return "refused: no such file, or the area may not be read\n";
    case CRUX_FILE_SERVICE_ERR_INVALID_ARGUMENT:
        return "refused: not a valid area or file name\n";
    case CRUX_FILE_SERVICE_ERR_BUSY:
        return "refused: the file is being written, try again\n";
    case CRUX_FILE_SERVICE_ERR_LIMIT:
        return "refused: the file is too large for this device\n";
    case CRUX_FILE_SERVICE_ERR_NO_RESOURCES:
        return "refused: too many open files, try again\n";
    case CRUX_FILE_SERVICE_ERR_SESSION_INVALID:
        return NULL;
    default:
        return "refused: the file could not be opened\n";
    }
}

static crux_cli_result_t apply(crux_cli_call_t *call, size_t argc, const char *const *argv,
                               void *context)
{
    (void)argc;
    (void)context;
    if (!allowed(call, CRUX_UPDATE_PERMISSION_INSTALL)) {
        return CRUX_CLI_ERR_DENIED;
    }
    crux_update_management_actor_t actor;
    actor_of(call, &actor);
    update_file_source_t state;
    crux_update_source_t source;
    crux_file_service_result_t opened =
        update_file_source_open(&state, crux_cli_session(call), argv[0], argv[1], &source);
    if (opened != CRUX_FILE_SERVICE_OK) {
        /* Every refused open is recorded here. The File service also records three of them
         * itself: a denied permission (through Access), a rejected name and a storage failure. */
        crux_update_management_port_event(CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED, &actor,
                                          CRUX_UPDATE_ERR_SOURCE, NULL);
        const char *text = open_text(opened);
        return text == NULL ? CRUX_CLI_ERR_DENIED : fail(call, text);
    }
    agent_call_starts(&actor);
    crux_update_result_t result = crux_update_begin(&source);
    agent_call_ended(&actor);
    update_file_source_close(&state);

    bool failed = after_checks(result, &state);
    crux_update_management_event_t event = begin_event(result, failed);
    crux_update_management_port_event(
        event, &actor, result, event == CRUX_UPDATE_MANAGEMENT_EVENT_REQUESTED ? argv[0] : NULL);
    if (result == CRUX_UPDATE_OK) {
        return say(call, "image checked and staged: a restart boots the image on trial, then run "
                         "'update confirm'\n");
    }
    return fail(call, begin_text(result, failed));
}

/* ---- update status --------------------------------------------------------------------------- */

static const char *state_name(crux_update_state_t state)
{
    static const char *const names[] = {
        "not started", "unavailable",  "idle",   "outcome",  "testing",       "checked", "recorded",
        "erased",      "body written", "staged", "verified", "waiting reset", "failed",
    };
    return (size_t)state < sizeof(names) / sizeof(names[0]) ? names[state] : "unknown";
}

static const char *result_name(crux_update_result_t result)
{
    static const char *const names[] = {
        "ok",      "invalid argument", "not ready",    "busy",    "not confirmed", "state",
        "source",  "format",           "load address", "length",  "too large",     "not newer",
        "hash",    "signature",        "record",       "erase",   "write",         "verify",
        "request", "cancelled",        "io",           "counter", "counter io",
    };
    size_t index = (size_t)(-(int)result);
    return result <= 0 && index < sizeof(names) / sizeof(names[0]) ? names[index] : "other";
}

static const char *outcome_name(crux_image_outcome_t outcome)
{
    static const char *const names[] = {"none", "testing", "confirmed", "not booted", "reverted"};
    return (size_t)outcome < sizeof(names) / sizeof(names[0]) ? names[outcome] : "unknown";
}

static crux_cli_result_t line(crux_cli_call_t *call, char *buffer, size_t capacity, int length)
{
    if (length < 0 || (size_t)length >= capacity) {
        return CRUX_CLI_ERR_FAILED;
    }
    return crux_cli_write(call, buffer, (size_t)length);
}

static crux_cli_result_t status(crux_cli_call_t *call, size_t argc, const char *const *argv,
                                void *context)
{
    (void)argc;
    (void)argv;
    (void)context;
    if (!allowed(call, CRUX_UPDATE_PERMISSION_READ)) {
        return CRUX_CLI_ERR_DENIED;
    }
    crux_update_status_t s;
    if (crux_update_status_get(&s) != CRUX_UPDATE_OK) {
        return fail(call, "busy: the status changed while it was read, try again\n");
    }
    char text[80];
    crux_cli_result_t result = line(
        call, text, sizeof(text), snprintf(text, sizeof(text), "state: %s\n", state_name(s.state)));
    if (result == CRUX_CLI_OK) {
        result =
            line(call, text, sizeof(text),
                 snprintf(text, sizeof(text), "last result: %s\n", result_name(s.last_result)));
    }
    if (result == CRUX_CLI_OK &&
        (s.state == CRUX_UPDATE_STATE_OUTCOME || s.state == CRUX_UPDATE_STATE_TESTING)) {
        result = line(call, text, sizeof(text),
                      snprintf(text, sizeof(text), "outcome: %s\n", outcome_name(s.outcome)));
    }
    if (result == CRUX_CLI_OK && s.attempt_present) {
        result = line(call, text, sizeof(text),
                      snprintf(text, sizeof(text), "attempt: version %u.%u.%u\n",
                               (unsigned)s.attempt.version.major, (unsigned)s.attempt.version.minor,
                               (unsigned)s.attempt.version.revision));
    }
    if (result == CRUX_CLI_OK) {
        result = line(call, text, sizeof(text),
                      snprintf(text, sizeof(text), "progress: %lu of %lu bytes\n",
                               (unsigned long)s.progress_done, (unsigned long)s.progress_total));
    }
    if (result == CRUX_CLI_OK && s.record_lost) {
        result = say(call, "note: the attempt record was unreadable at start\n");
    }
    if (result == CRUX_CLI_OK && s.slot_staged) {
        result =
            say(call, "note: a staged image remains; the bootloader refuses it at the restart\n");
    }
    if (result == CRUX_CLI_OK && s.stored_minimum_reset) {
        result =
            say(call, "note: the stored security counter minimum was not valid at this boot\n");
    }
    if (result == CRUX_CLI_OK && s.stored_minimum_behind) {
        result = say(call, "note: the stored security counter minimum is not yet written\n");
    }
    return result;
}

/* ---- update confirm, acknowledge and cancel -------------------------------------------------- */

/* Records a refusal of the agent, which changed nothing, then says @p text as a failed command. */
static crux_cli_result_t refuse(crux_cli_call_t *call, const crux_update_management_actor_t *actor,
                                crux_update_result_t result, const char *text)
{
    crux_update_management_port_event(CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED, actor, result, NULL);
    return fail(call, text);
}

static crux_cli_result_t confirm(crux_cli_call_t *call, size_t argc, const char *const *argv,
                                 void *context)
{
    (void)argc;
    (void)argv;
    (void)context;
    if (!allowed(call, CRUX_UPDATE_PERMISSION_INSTALL)) {
        return CRUX_CLI_ERR_DENIED;
    }
    crux_update_management_actor_t actor;
    actor_of(call, &actor);
    agent_call_starts(&actor);
    crux_update_result_t result = crux_update_confirm();
    agent_call_ended(&actor);
    switch (result) {
    case CRUX_UPDATE_OK:
        crux_update_management_port_event(CRUX_UPDATE_MANAGEMENT_EVENT_CONFIRMED, &actor, result,
                                          NULL);
        return say(call, "running image confirmed\n");
    case CRUX_UPDATE_ERR_IO:
        crux_update_management_port_event(CRUX_UPDATE_MANAGEMENT_EVENT_FAILED, &actor, result,
                                          NULL);
        return fail(call, "failed: the confirmation could not be written, run the command again\n");
    case CRUX_UPDATE_ERR_STATE:
        return refuse(call, &actor, result, "refused: no image is on trial\n");
    case CRUX_UPDATE_ERR_BUSY:
        return refuse(call, &actor, result, TEXT_BUSY);
    case CRUX_UPDATE_ERR_NOT_READY:
        return refuse(call, &actor, result, TEXT_NOT_READY);
    default:
        return refuse(call, &actor, result, "failed: the update agent refused the request\n");
    }
}

static crux_cli_result_t acknowledge(crux_cli_call_t *call, size_t argc, const char *const *argv,
                                     void *context)
{
    (void)argc;
    (void)argv;
    (void)context;
    if (!allowed(call, CRUX_UPDATE_PERMISSION_INSTALL)) {
        return CRUX_CLI_ERR_DENIED;
    }
    crux_update_management_actor_t actor;
    actor_of(call, &actor);
    agent_call_starts(&actor);
    crux_update_result_t result = crux_update_acknowledge();
    agent_call_ended(&actor);
    switch (result) {
    case CRUX_UPDATE_OK:
        crux_update_management_port_event(CRUX_UPDATE_MANAGEMENT_EVENT_ACKNOWLEDGED, &actor, result,
                                          NULL);
        return say(call, "outcome acknowledged\n");
    case CRUX_UPDATE_ERR_RECORD:
        crux_update_management_port_event(CRUX_UPDATE_MANAGEMENT_EVENT_FAILED, &actor, result,
                                          NULL);
        return fail(call,
                    "failed: the attempt record could not be cleared, run the command again\n");
    case CRUX_UPDATE_ERR_STATE:
        return refuse(call, &actor, result, "refused: there is no outcome to acknowledge\n");
    case CRUX_UPDATE_ERR_BUSY:
        return refuse(call, &actor, result, TEXT_BUSY);
    case CRUX_UPDATE_ERR_NOT_READY:
        return refuse(call, &actor, result, TEXT_NOT_READY);
    default:
        return refuse(call, &actor, result, "failed: the update agent refused the request\n");
    }
}

static crux_cli_result_t cancel(crux_cli_call_t *call, size_t argc, const char *const *argv,
                                void *context)
{
    (void)argc;
    (void)argv;
    (void)context;
    if (!allowed(call, CRUX_UPDATE_PERMISSION_INSTALL)) {
        return CRUX_CLI_ERR_DENIED;
    }
    crux_update_management_actor_t actor;
    actor_of(call, &actor);
    crux_update_result_t result = crux_update_cancel();
    switch (result) {
    case CRUX_UPDATE_OK:
        crux_update_management_port_event(CRUX_UPDATE_MANAGEMENT_EVENT_CANCELLED, &actor, result,
                                          NULL);
        /* The agent stops only if it has not yet passed its last cancel point. */
        return say(call, "cancel requested: check 'update status' for the result\n");
    case CRUX_UPDATE_ERR_STATE:
        return refuse(call, &actor, result, "refused: no attempt is running\n");
    case CRUX_UPDATE_ERR_NOT_READY:
        return refuse(call, &actor, result, TEXT_NOT_READY);
    default:
        return refuse(call, &actor, result, "failed: the update agent refused the request\n");
    }
}

/* ---- the table ------------------------------------------------------------------------------- */

#define UPDATE_CHANNELS (CRUX_CLI_CHANNEL_SERIAL | CRUX_CLI_CHANNEL_SSH)

const crux_cli_command_t crux_update_agent_commands[UPDATE_AGENT_COMMAND_COUNT] = {
    CRUX_CLI_COMMAND("update apply", "check an image file, stage it and request a test boot",
                     CRUX_CLI_PERMISSION(CRUX_UPDATE_PERMISSION_INSTALL), 2, 2, UPDATE_CHANNELS,
                     apply, NULL),
    CRUX_CLI_COMMAND("update status", "show the update state",
                     CRUX_CLI_PERMISSION(CRUX_UPDATE_PERMISSION_READ), 0, 0, UPDATE_CHANNELS,
                     status, NULL),
    CRUX_CLI_COMMAND("update confirm", "keep the running image after its test boot",
                     CRUX_CLI_PERMISSION(CRUX_UPDATE_PERMISSION_INSTALL), 0, 0, UPDATE_CHANNELS,
                     confirm, NULL),
    CRUX_CLI_COMMAND("update acknowledge", "clear the reported outcome of the last update",
                     CRUX_CLI_PERMISSION(CRUX_UPDATE_PERMISSION_INSTALL), 0, 0, UPDATE_CHANNELS,
                     acknowledge, NULL),
    CRUX_CLI_COMMAND("update cancel", "ask a running update to stop before its test boot",
                     CRUX_CLI_PERMISSION(CRUX_UPDATE_PERMISSION_INSTALL), 0, 0, UPDATE_CHANNELS,
                     cancel, NULL),
};

const crux_cli_command_t *crux_update_agent_cli_commands(size_t *count)
{
    if (count != NULL) {
        *count = UPDATE_AGENT_COMMAND_COUNT;
    }
    return crux_update_agent_commands;
}
