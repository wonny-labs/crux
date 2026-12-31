/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The update commands on the real command line registry with its scripted access control, the real
 * File service over the File fake, and the update agent over its Host fakes (tests/update_agent
 * medium). The event port of the commands is a recording fake here; its provider over the security
 * events has its own suite.
 *
 * The File service's open, read and close are wrapped at link time (-Wl,--wrap), so that a case can
 * count the transfers that the commands open and close, and change the bytes of a file between the
 * agent's two reads. Access's check is wrapped too, so that a case can refuse the commands' own
 * check after the registry's check has passed.
 *
 * Built twice: over the default core, and over the core with the security counter check
 * (UPDATE_COMMANDS_COUNTER), which adds the counter cases.
 */
#include "../../support/child_exit/child_exit.h"
#include "cli_session_test.h"
#include "file_service_port.h"
#include "image_state_host.h"
#include "medium.h"
#include "update_agent_management_port.h"

#include <crux/file_service.h>
#include <crux/update_agent.h>
#include <crux/update_agent_cli.h>
#include <crux_access_adapter.h>
#include <fake_file.h>

#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* ---- the File service composition ---------------------------------------------------------- */

enum { ROOT_IMAGES = 0 };

static const crux_file_area_t areas[] = {
    {"images", ROOT_IMAGES, "images.read", "images.write", 65536u, 262144u, 8u, NULL,
     CRUX_FILE_SERVICE_MANAGED | CRUX_FILE_SERVICE_DIRECT},
};
static const crux_file_service_config_t file_config = {areas, 1u, NULL, 0u, true};

/* The File service's own event port: counted, not checked here. */
static unsigned file_events;
// NOLINTBEGIN(bugprone-easily-swappable-parameters): the private port fixes this signature
void crux_file_service_port_event(crux_file_service_event_t event, crux_access_session_t session,
                                  const char *area, const char *name, const char *new_name,
                                  bool storage_limit)
// NOLINTEND(bugprone-easily-swappable-parameters)
{
    (void)event;
    (void)session;
    (void)area;
    (void)name;
    (void)new_name;
    (void)storage_limit;
    ++file_events;
}

/* ---- wraps of the File service and of Access ------------------------------------------------- */

// NOLINTBEGIN(bugprone-reserved-identifier): GNU linker wrapping ABI
crux_file_service_result_t __real_crux_file_service_open(crux_access_session_t session,
                                                         const char *area, const char *name,
                                                         crux_file_service_open_t mode,
                                                         uint64_t declared_size,
                                                         crux_file_service_transfer_t **out);
crux_file_service_result_t __real_crux_file_service_close(crux_file_service_transfer_t **transfer);
crux_file_service_result_t __real_crux_file_service_read(crux_access_session_t session,
                                                         crux_file_service_transfer_t *transfer,
                                                         uint64_t offset, void *buffer,
                                                         size_t length, size_t *transferred);
crux_access_result_t __real_crux_access_check(crux_access_session_t session,
                                              const char *permission);

static int transfers_open;      /* Opened by a command and not yet closed. */
static unsigned transfer_opens; /* Successful opens. */
static unsigned file_reads;     /* Reads of a transfer. */
static bool flip_after_check;   /* Invert one byte of every read once the slot is erased. */
static bool fail_after_check;   /* Fail every read once the slot is erased. */
static bool slot_erased;
static unsigned deny_check_call;           /* Refuse the n-th Access check from now; 0: never. */
static unsigned end_session_at_check_call; /* End the session at the n-th check; 0: never. */
static void end_the_session(void);

/* Counts one Access check down; true at the n-th check. A count of 0 never fires. */
static bool count_down_to_this_check(unsigned *count)
{
    if (*count == 0u) {
        return false;
    }
    *count -= 1u;
    return *count == 0u;
}

crux_file_service_result_t __wrap_crux_file_service_open(crux_access_session_t session,
                                                         const char *area, const char *name,
                                                         crux_file_service_open_t mode,
                                                         uint64_t declared_size,
                                                         crux_file_service_transfer_t **out)
{
    crux_file_service_result_t result =
        __real_crux_file_service_open(session, area, name, mode, declared_size, out);
    if (result == CRUX_FILE_SERVICE_OK) {
        ++transfers_open;
        ++transfer_opens;
    }
    return result;
}

/* Set by a case: another session acknowledges the outcome when the apply closes its file, that
 * is after the agent's call has returned and before the command reports. */
static bool acknowledge_at_close;

crux_file_service_result_t __wrap_crux_file_service_close(crux_file_service_transfer_t **transfer)
{
    if (transfer != NULL && *transfer != NULL) {
        --transfers_open;
    }
    if (acknowledge_at_close) {
        acknowledge_at_close = false;
        CHECK(crux_update_acknowledge() == CRUX_UPDATE_OK);
    }
    return __real_crux_file_service_close(transfer);
}

crux_file_service_result_t __wrap_crux_file_service_read(crux_access_session_t session,
                                                         crux_file_service_transfer_t *transfer,
                                                         uint64_t offset, void *buffer,
                                                         size_t length, size_t *transferred)
{
    ++file_reads;
    if (fail_after_check && slot_erased) {
        return CRUX_FILE_SERVICE_ERR_IO;
    }
    crux_file_service_result_t result =
        __real_crux_file_service_read(session, transfer, offset, buffer, length, transferred);
    if (result == CRUX_FILE_SERVICE_OK && flip_after_check && slot_erased && *transferred > 0u) {
        ((uint8_t *)buffer)[0] ^= 0x01u;
    }
    return result;
}

crux_access_result_t __wrap_crux_access_check(crux_access_session_t session, const char *permission)
{
    if (count_down_to_this_check(&deny_check_call)) {
        cli_fake_access.check_calls += 1;
        cli_fake_access.check_denials += 1;
        return CRUX_ACCESS_ERR_DENIED;
    }
    if (count_down_to_this_check(&end_session_at_check_call)) {
        end_the_session();
    }
    return __real_crux_access_check(session, permission);
}
// NOLINTEND(bugprone-reserved-identifier)

/* ---- the session's origin, which the command line's fake Access does not provide --------------
 */

/* Set when a case ends the session: its user, origin and checks then answer SESSION_INVALID. */
static bool session_ended;

/* The channel of the test's own session. Every other session is on SSH. */
static crux_access_channel_t own_channel = CRUX_ACCESS_CHANNEL_SSH;

/* Origin SSH, with the session's value as a 4-byte address, so that a record shows its session. */
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): crux/access.h fixes this signature
crux_access_result_t crux_access_session_origin(crux_access_session_t session, uint8_t *channel,
                                                uint8_t source[16], uint8_t *source_length)
{
    if (session_ended || session.value == 0u) {
        return CRUX_ACCESS_ERR_SESSION_INVALID;
    }
    memset(source, 0, 16u);
    for (unsigned i = 0; i < 4u; ++i) {
        source[i] = (uint8_t)(session.value >> (8u * i));
    }
    *channel = (uint8_t)(session.value == CLI_FAKE_ACCESS_SESSION.value ? own_channel
                                                                        : CRUX_ACCESS_CHANNEL_SSH);
    *source_length = 4u;
    return CRUX_ACCESS_OK;
}

/* Ends the session of every command: Access then refuses it everywhere, as after a logout. */
static void end_the_session(void)
{
    session_ended = true;
    cli_fake_access.user_result = CRUX_ACCESS_ERR_SESSION_INVALID;
    cli_fake_access.check_result = CRUX_ACCESS_ERR_SESSION_INVALID;
}

/* ---- the recording event port ---------------------------------------------------------------- */

typedef struct {
    crux_update_management_event_t event;
    crux_access_session_t session; /* From the actor's address; zero when it names nobody. */
    char user[CRUX_ACCESS_NAME_SIZE];
    crux_update_result_t reason;
    char source[16];
} recorded_t;

static recorded_t recorded[16];
static unsigned recorded_count;

void crux_update_management_port_event(crux_update_management_event_t event,
                                       const crux_update_management_actor_t *actor,
                                       crux_update_result_t reason, const char *area)
{
    if (recorded_count < sizeof(recorded) / sizeof(recorded[0])) {
        recorded_t *r = &recorded[recorded_count];
        memset(r, 0, sizeof(*r));
        r->event = event;
        if (actor != NULL && actor->channel == (uint8_t)CRUX_ACCESS_CHANNEL_SSH &&
            actor->address_length == 4u) {
            for (unsigned i = 0; i < 4u; ++i) {
                r->session.value |= (uint32_t)actor->address[i] << (8u * i);
            }
        }
        if (actor != NULL) {
            (void)snprintf(r->user, sizeof(r->user), "%s", actor->user);
        }
        r->reason = reason;
        (void)snprintf(r->source, sizeof(r->source), "%s", area != NULL ? area : "");
    }
    ++recorded_count;
}

/* Record @p i is @p event with @p reason, and names the test's own session and its user. */
static void expect_record_at(unsigned i, crux_update_management_event_t event,
                             crux_update_result_t reason)
{
    CHECK(i < recorded_count);
    if (i >= recorded_count || i >= sizeof(recorded) / sizeof(recorded[0])) {
        return;
    }
    CHECK(recorded[i].event == event);
    CHECK(recorded[i].reason == reason);
    CHECK(strcmp(recorded[i].user, "alice") == 0);
    CHECK(recorded[i].session.value == CLI_FAKE_ACCESS_SESSION.value);
}

/* ---- fixture ------------------------------------------------------------------------------------
 */

#define IMAGE_FILE "fw.img"
#define SECOND_SESSION ((crux_access_session_t){0x6B6Bu})

static uint8_t image[MEDIUM_IMAGE_MAX + 64u];
static const crux_cli_command_t *table;
static size_t table_count;

static void put_file(const char *name, const uint8_t *data, size_t size)
{
    crux_file_t *file = NULL;
    size_t written = 0;
    CHECK(crux_file_open_at(ROOT_IMAGES, name, CRUX_FILE_CREATE_REPLACE, &file) == CRUX_FILE_OK);
    if (size > 0u) {
        CHECK(crux_file_write(file, data, size, &written) == CRUX_FILE_OK);
        CHECK(written == size);
    }
    CHECK(crux_file_sync(file) == CRUX_FILE_OK);
    CHECK(crux_file_close(&file) == CRUX_FILE_OK);
}

static size_t build(const medium_image_spec_t *spec)
{
    return medium_image_build(spec, image, sizeof(image));
}

static size_t put_image(uint8_t major, uint8_t minor, uint16_t revision)
{
    medium_image_spec_t spec = medium_image_default(major, minor, revision);
    size_t size = build(&spec);
    put_file(IMAGE_FILE, image, size);
    return size;
}

/* Everything starts from nothing, as at a boot, and the agent starts. */
static void start_everything(bool start_agent)
{
    crux_file_fake_reset();
    CHECK(crux_file_fake_bind_root(ROOT_IMAGES, "/card/images") == CRUX_FILE_OK);
    medium_init();
    table = crux_update_agent_cli_commands(&table_count);
    cli_test_begin_table(table, table_count);
    CHECK(crux_file_service_start(&file_config) == CRUX_FILE_SERVICE_OK);
    if (start_agent) {
        CHECK(crux_update_start(&medium_config) == CRUX_UPDATE_OK);
    }
    transfers_open = 0;
    transfer_opens = 0;
    file_reads = 0;
    flip_after_check = false;
    fail_after_check = false;
    slot_erased = false;
    deny_check_call = 0;
    end_session_at_check_call = 0;
    session_ended = false;
    acknowledge_at_close = false;
    recorded_count = 0;
}

static void grant_operator(void)
{
    cli_test_grant(CRUX_UPDATE_PERMISSION_INSTALL);
    cli_test_grant(CRUX_UPDATE_PERMISSION_READ);
    cli_test_grant("images.read");
}

/* Runs one line as exec on SSH, and returns its exit status. */
static int run(const char *line)
{
    int status = -1;
    cli_test_output_clear();
    CHECK(cli_test_exec(line, CRUX_ACCESS_CHANNEL_SSH, &status) == CRUX_CLI_OK);
    return status;
}

static bool said(const char *text)
{
    return strstr(cli_test_output(), text) != NULL;
}

/* Runs one line as exec on SSH, whose session ends while the command runs. The command line then
 * gives "session ended" and status 1, and nothing of the command's own answer. */
static void run_while_the_session_ends(const char *line)
{
    int status = -1;
    cli_test_output_clear();
    CHECK(!session_ended);
    CHECK(cli_test_exec(line, CRUX_ACCESS_CHANNEL_SSH, &status) == CRUX_CLI_ERR_DENIED);
    CHECK(session_ended);
    CHECK(status == 1);
    CHECK(strcmp(cli_test_output(), "session ended\n") == 0);
}

static crux_update_status_t status_now(void)
{
    crux_update_status_t status;
    memset(&status, 0, sizeof(status));
    CHECK(crux_update_status_get(&status) == CRUX_UPDATE_OK);
    return status;
}

/* The staging slot and the attempt record as a fresh medium leaves them. */
static void expect_slot_and_record_untouched(void)
{
    CHECK(medium_slot_write_count(1) == 0u);
    CHECK(medium_slot_blank(1));
    CHECK(!medium_record_get(NULL));
}

static void expect_all_transfers_closed(void)
{
    CHECK(transfers_open == 0);
}

/* The bytes of the output are text: no image byte can reach it. */
static void expect_printable_output(void)
{
    for (const char *c = cli_test_output(); *c != '\0'; ++c) {
        CHECK(*c == '\n' || (*c >= 0x20 && *c < 0x7F));
    }
}

/* ---- criterion 1, and the table ----------------------------------------------------------------
 */

static void the_table_is_what_the_registry_takes(void)
{
    start_everything(true);
    CHECK(table_count == 5u);
    CHECK(crux_cli_registry_ready());
    static const char *const names[] = {"update apply", "update status", "update confirm",
                                        "update acknowledge", "update cancel"};
    for (size_t i = 0; i < 5u; ++i) {
        CHECK(strcmp(table[i].name, names[i]) == 0);
        CHECK(table[i].access_class == CRUX_CLI_ACCESS_PERMISSION);
        CHECK(table[i].flags == (CRUX_CLI_CHANNEL_SERIAL | CRUX_CLI_CHANNEL_SSH));
        CHECK(strcmp(table[i].permission,
                     i == 1u ? CRUX_UPDATE_PERMISSION_READ : CRUX_UPDATE_PERMISSION_INSTALL) == 0);
    }
    CHECK(strcmp(CRUX_UPDATE_PERMISSION_INSTALL, "update.install") == 0);
    CHECK(strcmp(CRUX_UPDATE_PERMISSION_READ, "update.read") == 0);
    CHECK(table[0].min_args == 2u && table[0].max_args == 2u);
    for (size_t i = 1; i < 5u; ++i) {
        CHECK(table[i].min_args == 0u && table[i].max_args == 0u);
    }
}

static void apply_stages_a_valid_image_and_asks_for_a_test_boot(void)
{
    start_everything(true);
    grant_operator();
    put_image(1, 1, 0);
    CHECK(run("update apply images " IMAGE_FILE) == 0);
    CHECK(said("a restart boots the image on trial"));
    CHECK(status_now().state == CRUX_UPDATE_STATE_WAITING_RESET);
    CHECK(medium_slot_state(1) == CRUX_IMAGE_SLOT_PENDING_TEST);
    CHECK(transfer_opens == 1u);
    expect_all_transfers_closed();
    expect_printable_output();
    CHECK(recorded_count == 1u);
    CHECK(recorded[0].event == CRUX_UPDATE_MANAGEMENT_EVENT_REQUESTED);
    CHECK(recorded[0].reason == CRUX_UPDATE_OK);
    CHECK(strcmp(recorded[0].source, "images") == 0);
    CHECK(recorded[0].session.value == CLI_FAKE_ACCESS_SESSION.value);
}

static void apply_works_on_serial_too(void)
{
    start_everything(true);
    grant_operator();
    put_image(1, 1, 0);
    cli_test_output_clear();
    CHECK(cli_test_session("update apply images " IMAGE_FILE "\n", false,
                           CRUX_ACCESS_CHANNEL_SERIAL) == CRUX_CLI_ERR_OUTPUT);
    CHECK(said("a restart boots the image on trial"));
    CHECK(status_now().state == CRUX_UPDATE_STATE_WAITING_RESET);
    expect_all_transfers_closed();
}

/* ---- criteria 2 and 3 -------------------------------------------------------------------------
 */

static void without_the_permission_the_command_is_hidden(void)
{
    start_everything(true);
    cli_test_grant("images.read");
    put_image(1, 1, 0);
    unsigned reads = crux_file_fake_calls(CRUX_FILE_FAKE_READ);
    CHECK(run("update apply images " IMAGE_FILE) == 127);
    CHECK(said("unknown command"));
    CHECK(cli_fake_access.check_denials == 1u); /* Access records one denial. */
    CHECK(transfer_opens == 0u && file_reads == 0u);
    CHECK(crux_file_fake_calls(CRUX_FILE_FAKE_READ) == reads);
    expect_slot_and_record_untouched();
    CHECK(recorded_count == 0u);
}

static void the_commands_check_the_permission_themselves(void)
{
    start_everything(true);
    grant_operator();
    put_image(1, 1, 0);
    /* The registry's check is the first and passes; the command's own is the second. */
    deny_check_call = 2u;
    CHECK(run("update apply images " IMAGE_FILE) == 1);
    CHECK(said("permission denied"));
    CHECK(cli_fake_access.check_denials == 1u);
    CHECK(transfer_opens == 0u && file_reads == 0u);
    expect_slot_and_record_untouched();
    CHECK(recorded_count == 0u);
    CHECK(status_now().state == CRUX_UPDATE_STATE_IDLE);

    static const char *const others[] = {"update status", "update confirm", "update acknowledge",
                                         "update cancel"};
    for (size_t i = 0; i < 4u; ++i) {
        deny_check_call = 2u;
        CHECK(run(others[i]) == 1);
        CHECK(said("permission denied"));
    }
    CHECK(recorded_count == 0u);
}

/* The one update record of a file that could not be opened: refused, reason source, named. */
static void expect_open_refusal_recorded(void)
{
    CHECK(recorded_count == 1u);
    CHECK(recorded[0].event == CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED);
    CHECK(recorded[0].reason == CRUX_UPDATE_ERR_SOURCE);
    CHECK(strcmp(recorded[0].user, "alice") == 0);
    CHECK(recorded[0].source[0] == '\0'); /* No area or file name for a refusal. */
}

static void an_area_the_session_may_not_see_is_refused_by_the_file_service(void)
{
    start_everything(true);
    cli_test_grant(CRUX_UPDATE_PERMISSION_INSTALL);
    put_image(1, 1, 0);
    unsigned reads = crux_file_fake_calls(CRUX_FILE_FAKE_READ);
    CHECK(run("update apply images " IMAGE_FILE) == 1);
    CHECK(said("refused: no such file, or the area may not be read"));
    CHECK(cli_fake_access.check_denials == 1u); /* The File service's check of images.read. */
    CHECK(strcmp(cli_fake_access.last_permission, "images.read") == 0);
    CHECK(transfer_opens == 0u && file_reads == 0u);
    CHECK(crux_file_fake_calls(CRUX_FILE_FAKE_READ) == reads);
    CHECK(file_events == 0u);
    expect_slot_and_record_untouched();
    /* Two records in all: Access's denial and this one. */
    expect_open_refusal_recorded();
}

static void an_area_the_session_may_only_write_is_refused_the_same_way(void)
{
    start_everything(true);
    cli_test_grant(CRUX_UPDATE_PERMISSION_INSTALL);
    cli_test_grant("images.write");
    put_image(1, 1, 0);
    CHECK(run("update apply images " IMAGE_FILE) == 1);
    CHECK(said("refused: no such file, or the area may not be read"));
    CHECK(cli_fake_access.check_denials == 1u);
    CHECK(transfer_opens == 0u && file_reads == 0u);
    expect_slot_and_record_untouched();
    expect_open_refusal_recorded();
}

/* Row 0: no such file; row 1: no such area; row 2: a name the File service refuses; row 3: a
 * storage failure at the open. The File service records rows 2 and 3 itself as well. */
static const struct {
    const char *line;
    const char *answer;
    unsigned file_records;
    bool storage_fails;
} open_refusals[] = {
    {"update apply images missing.img", "refused: no such file, or the area may not be read", 0u,
     false},
    {"update apply nowhere " IMAGE_FILE, "refused: no such file, or the area may not be read", 0u,
     false},
    {"update apply images ../" IMAGE_FILE, "refused: not a valid area or file name", 1u, false},
    {"update apply images " IMAGE_FILE, "refused: the file could not be opened", 1u, true},
};
static size_t open_refusal_row;

static void a_file_that_cannot_be_opened_is_refused_and_recorded(void)
{
    start_everything(true);
    grant_operator();
    put_image(1, 1, 0);
    if (open_refusals[open_refusal_row].storage_fails) {
        crux_file_fake_fail(CRUX_FILE_FAKE_OPEN, 0u, CRUX_FILE_ERR_IO);
    }
    unsigned denials = cli_fake_access.check_denials;
    unsigned file_records = file_events;
    CHECK(run(open_refusals[open_refusal_row].line) == 1);
    CHECK(said(open_refusals[open_refusal_row].answer));
    CHECK(cli_fake_access.check_denials == denials); /* No Access record. */
    CHECK(file_events - file_records == open_refusals[open_refusal_row].file_records);
    CHECK(transfer_opens == 0u);
    expect_slot_and_record_untouched();
    expect_open_refusal_recorded();
}

static void a_session_that_ends_before_the_open_is_still_named(void)
{
    start_everything(true);
    grant_operator();
    put_image(1, 1, 0);
    /* The registry's check and the command's own pass; the File service's open sees the end. */
    end_session_at_check_call = 3u;
    CHECK(run("update apply images " IMAGE_FILE) == 1);
    CHECK(session_ended);
    CHECK(transfer_opens == 0u && file_reads == 0u);
    expect_slot_and_record_untouched();
    expect_open_refusal_recorded();
}

/* ---- criterion 4 -------------------------------------------------------------------------------
 */

typedef struct {
    const char *name;
    crux_update_result_t reason;
    const char *message;
} refusal_t;

#define TEXT_COUNTER "refused: the image's security counter is missing or too low"
#define TEXT_COUNTER_STORE_REFUSAL "refused: the stored security counter minimum could not be used"
#define TEXT_COUNTER_STORE_FAILURE                                                                 \
    "failed: the stored security counter minimum could not be written"

/* Applies the file as it is and checks a refusal: its own words, nothing written, one event. */
static void expect_refusal(const refusal_t *row)
{
    crux_update_state_t before = status_now().state;
    CHECK(run("update apply images " IMAGE_FILE) == 1);
    if (!said(row->message)) {
        printf("FAIL refusal %s: [%s]\n", row->name, cli_test_output());
        ++cli_test_failures;
    }
    expect_slot_and_record_untouched();
    expect_all_transfers_closed();
    CHECK(status_now().state == before);
    CHECK(recorded_count == 1u);
    CHECK(recorded[0].event == CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED);
    CHECK(recorded[0].reason == row->reason);
}

static const refusal_t refusals[] = {
    {"format", CRUX_UPDATE_ERR_FORMAT, "refused: not an image in the expected format"},
    {"load address", CRUX_UPDATE_ERR_LOAD_ADDRESS,
     "refused: the image is not built for this load address"},
    {"length", CRUX_UPDATE_ERR_LENGTH, "refused: the image length does not match the file size"},
    {"too large", CRUX_UPDATE_ERR_TOO_LARGE, "refused: the image does not fit the staging slot"},
    {"not newer", CRUX_UPDATE_ERR_NOT_NEWER,
     "refused: the image is not newer than the running one"},
    {"hash", CRUX_UPDATE_ERR_HASH, "refused: the image hash does not match"},
    {"signature", CRUX_UPDATE_ERR_SIGNATURE,
     "refused: the signature is missing or not from a trusted key, or the key-hash entry is "
     "missing or wrong"},
    {"counter", CRUX_UPDATE_ERR_COUNTER, TEXT_COUNTER},
    {"counter store", CRUX_UPDATE_ERR_COUNTER_IO, TEXT_COUNTER_STORE_REFUSAL},
    {"on trial", CRUX_UPDATE_ERR_NOT_CONFIRMED,
     "refused: the running image is on trial, confirm it first"},
    {"busy", CRUX_UPDATE_ERR_BUSY,
     "busy: an update command is running, or a test boot is already requested"},
};

static void each_refusal_has_its_own_words(void)
{
    for (size_t i = 0; i < sizeof(refusals) / sizeof(refusals[0]); ++i) {
        for (size_t j = i + 1u; j < sizeof(refusals) / sizeof(refusals[0]); ++j) {
            CHECK(strcmp(refusals[i].message, refusals[j].message) != 0);
        }
    }
}

/* The refusal row that refused_by_its_check() runs; set before the case forks. */
static size_t refusal_row;

/* One refusal of the agent's checks per case, because the File service starts once per process. */
static void refused_by_its_check(void)
{
    medium_image_spec_t spec;
    size_t size;

    start_everything(refusal_row != 7u && refusal_row != 8u);
    grant_operator();
    switch (refusal_row) {
    case 0:
        size = put_image(1, 1, 0);
        image[0] ^= 0xFFu;
        put_file(IMAGE_FILE, image, size);
        break;
    case 1:
        spec = medium_image_default(1, 1, 0);
        spec.load_address = MEDIUM_LOAD_ADDRESS + 0x1000u;
        put_file(IMAGE_FILE, image, build(&spec));
        break;
    case 2:
        size = put_image(1, 1, 0);
        put_file(IMAGE_FILE, image, size + 16u);
        break;
    case 3:
        spec = medium_image_default(1, 1, 0);
        spec.body_size = MEDIUM_SLOT_SIZE - MEDIUM_TRAILER_SIZE - MEDIUM_HEADER_SIZE;
        put_file(IMAGE_FILE, image, build(&spec));
        break;
    case 4:
        put_image(1, 0, 0);
        break;
    case 5:
        size = put_image(1, 1, 0);
        image[MEDIUM_HEADER_SIZE + 10u] ^= 0x01u;
        put_file(IMAGE_FILE, image, size);
        break;
    case 6:
        size = put_image(1, 1, 0);
        medium_image_sign_with_untrusted_key(image, size);
        put_file(IMAGE_FILE, image, size);
        break;
    case 7:
        medium_counter_set(MEDIUM_COUNTER_OK, 5u);
        CHECK(crux_update_start(&medium_config) == CRUX_UPDATE_OK);
        put_image(1, 1, 0); /* Its counter is 1. */
        break;
    default:
        medium_counter_set(MEDIUM_COUNTER_IO, 0u);
        CHECK(crux_update_start(&medium_config) == CRUX_UPDATE_OK);
        put_image(1, 1, 0);
        break;
    }
    expect_refusal(&refusals[refusal_row]);
}

/* The words of the signature refusal name the key-hash entry too: here the signature is good. */
static void a_bad_key_hash_entry_is_refused_with_words_that_name_it(void)
{
    static const medium_key_hash_entry_t entries[] = {
        MEDIUM_KEY_HASH_ENTRY_NONE, MEDIUM_KEY_HASH_ENTRY_DUPLICATE, MEDIUM_KEY_HASH_ENTRY_SHORT,
        MEDIUM_KEY_HASH_ENTRY_LAST};

    start_everything(true);
    grant_operator();
    for (size_t i = 0; i < sizeof(entries) / sizeof(entries[0]); ++i) {
        medium_image_spec_t spec = medium_image_default(1, 1, 0);
        spec.key_hash_entry = entries[i];
        put_file(IMAGE_FILE, image, build(&spec));
        recorded_count = 0;
        expect_refusal(&refusals[6]);
        CHECK(said("key-hash entry"));
    }
}

static void apply_on_trial_is_refused(void)
{
    /* An applied image, a restart, and a second apply before the confirm. */
    start_everything(true);
    grant_operator();
    put_image(1, 1, 0);
    CHECK(run("update apply images " IMAGE_FILE) == 0);
    medium_reboot();
    CHECK(crux_update_start(&medium_config) == CRUX_UPDATE_OK);
    CHECK(status_now().state == CRUX_UPDATE_STATE_TESTING);
    put_image(1, 2, 0);
    recorded_count = 0;
    {
        size_t writes = medium_slot_write_count(0) + medium_slot_write_count(1);
        CHECK(run("update apply images " IMAGE_FILE) == 1);
        CHECK(said(refusals[9].message));
        CHECK(medium_slot_write_count(0) + medium_slot_write_count(1) == writes);
        CHECK(recorded_count == 1u && recorded[0].reason == CRUX_UPDATE_ERR_NOT_CONFIRMED);
        expect_all_transfers_closed();
    }
}

static void apply_after_a_request_is_busy(void)
{
    start_everything(true);
    grant_operator();
    put_image(1, 1, 0);
    CHECK(run("update apply images " IMAGE_FILE) == 0);
    recorded_count = 0;
    {
        size_t writes = medium_slot_write_count(1);
        CHECK(run("update apply images " IMAGE_FILE) == 1);
        CHECK(said(refusals[10].message));
        CHECK(medium_slot_write_count(1) == writes);
        CHECK(recorded_count == 1u && recorded[0].reason == CRUX_UPDATE_ERR_BUSY);
        CHECK(status_now().state == CRUX_UPDATE_STATE_WAITING_RESET);
        expect_all_transfers_closed();
    }
}

static void an_agent_that_has_not_started_says_so(void)
{
    start_everything(false);
    grant_operator();
    put_image(1, 1, 0);
    CHECK(run("update apply images " IMAGE_FILE) == 1);
    CHECK(said("update agent not ready"));
    expect_slot_and_record_untouched();
    expect_all_transfers_closed();
    CHECK(run("update confirm") == 1);
    CHECK(said("update agent not ready"));
    CHECK(run("update acknowledge") == 1);
    CHECK(said("update agent not ready"));
    CHECK(run("update cancel") == 1);
    CHECK(said("refused: no attempt is running"));
    CHECK(run("update status") == 0);
    CHECK(said("state: not started\n"));
    /* The apply, the confirm and the acknowledge: one refusal each, with its actor; the cancel: a
     * refusal for the agent's state, because no attempt is running. */
    CHECK(recorded_count == 4u);
    for (unsigned i = 0; i < 3u; ++i) {
        expect_record_at(i, CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED, CRUX_UPDATE_ERR_NOT_READY);
    }
    expect_record_at(3u, CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED, CRUX_UPDATE_ERR_STATE);
}

static void an_empty_file_is_not_an_image(void)
{
    start_everything(true);
    grant_operator();
    put_file(IMAGE_FILE, image, 0u);
    CHECK(run("update apply images " IMAGE_FILE) == 1);
    CHECK(said("refused: not an image in the expected format"));
    expect_slot_and_record_untouched();
    expect_all_transfers_closed();
}

/* ---- criterion 5 -------------------------------------------------------------------------------
 */

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the progress port fixes this signature
static void note_erase(crux_update_state_t phase, uint32_t done, uint32_t total)
{
    (void)done;
    (void)total;
    if (phase == CRUX_UPDATE_STATE_ERASED) {
        slot_erased = true;
    }
}

static void a_file_that_changes_after_the_check_is_never_requested(void)
{
    start_everything(true);
    grant_operator();
    put_image(1, 1, 0);
    flip_after_check = true;
    medium_set_progress_hook(note_erase);
    CHECK(run("update apply images " IMAGE_FILE) == 1);
    CHECK(slot_erased);
    CHECK(said("failed: the staged copy does not match the checked image"));
    crux_update_status_t status = status_now();
    CHECK(status.state == CRUX_UPDATE_STATE_FAILED);
    CHECK(status.last_result == CRUX_UPDATE_ERR_VERIFY);
    CHECK(medium_slot_state(1) != CRUX_IMAGE_SLOT_PENDING_TEST);
    expect_all_transfers_closed();
    CHECK(recorded_count == 1u);
    CHECK(recorded[0].event == CRUX_UPDATE_MANAGEMENT_EVENT_FAILED);
    CHECK(recorded[0].reason == CRUX_UPDATE_ERR_VERIFY);
}

static void a_file_that_cannot_be_read_while_staging_fails_the_attempt(void)
{
    start_everything(true);
    grant_operator();
    put_image(1, 1, 0);
    /* The check reads the whole file; the reads of the second pass fail. */
    fail_after_check = true;
    medium_set_progress_hook(note_erase);
    CHECK(run("update apply images " IMAGE_FILE) == 1);
    CHECK(said("failed: the file could not be read while staging"));
    crux_update_status_t status = status_now();
    CHECK(status.state == CRUX_UPDATE_STATE_FAILED);
    CHECK(status.last_result == CRUX_UPDATE_ERR_SOURCE);
    CHECK(medium_slot_state(1) != CRUX_IMAGE_SLOT_PENDING_TEST);
    CHECK(recorded_count == 1u);
    CHECK(recorded[0].event == CRUX_UPDATE_MANAGEMENT_EVENT_FAILED);
    CHECK(recorded[0].reason == CRUX_UPDATE_ERR_SOURCE);
    expect_all_transfers_closed();
}

static void a_file_that_cannot_be_read_while_checking_is_refused(void)
{
    start_everything(true);
    grant_operator();
    put_image(1, 1, 0);
    crux_file_fake_fail(CRUX_FILE_FAKE_READ, 0u, CRUX_FILE_ERR_IO);
    CHECK(run("update apply images " IMAGE_FILE) == 1);
    CHECK(said("refused: the file could not be read"));
    CHECK(status_now().state == CRUX_UPDATE_STATE_IDLE);
    CHECK(status_now().last_result == CRUX_UPDATE_ERR_SOURCE);
    expect_slot_and_record_untouched();
    CHECK(recorded_count == 1u);
    CHECK(recorded[0].event == CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED);
    CHECK(recorded[0].reason == CRUX_UPDATE_ERR_SOURCE);
    expect_all_transfers_closed();
}

/* ---- refused or failed: decided by what happened in this call ---------------------------------
 */

/* A failed attempt: the attempt record cannot be stored, so the state is FAILED. */
static void to_failed(void)
{
    start_everything(true);
    grant_operator();
    put_image(1, 1, 0);
    medium_record_fail_next_store(true);
    CHECK(run("update apply images " IMAGE_FILE) == 1);
    CHECK(status_now().state == CRUX_UPDATE_STATE_FAILED);
    recorded_count = 0;
}

/* Row 0 fails the first read of the check; row 1 a read inside its front-to-back pass. */
static unsigned check_read_skip;

static void a_check_refusal_after_a_failed_attempt_is_a_refusal(void)
{
    to_failed();
    unsigned reads = file_reads;
    crux_file_fake_fail(CRUX_FILE_FAKE_READ, check_read_skip, CRUX_FILE_ERR_IO);
    CHECK(run("update apply images " IMAGE_FILE) == 1);
    CHECK(file_reads - reads == check_read_skip + 1u);
    CHECK(said("refused: the file could not be read"));
    CHECK(!said("failed:"));
    CHECK(status_now().state == CRUX_UPDATE_STATE_FAILED); /* A refusal changes nothing. */
    CHECK(recorded_count == 1u);
    CHECK(recorded[0].event == CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED);
    CHECK(recorded[0].reason == CRUX_UPDATE_ERR_SOURCE);
    expect_all_transfers_closed();
}

static void a_failure_stays_a_failure_when_another_session_acknowledges_it(void)
{
    start_everything(true);
    grant_operator();
    put_image(1, 1, 0);
    fail_after_check = true;
    medium_set_progress_hook(note_erase);
    acknowledge_at_close = true;
    CHECK(run("update apply images " IMAGE_FILE) == 1);
    CHECK(!acknowledge_at_close);
    CHECK(status_now().state == CRUX_UPDATE_STATE_IDLE); /* The other session's acknowledge. */
    CHECK(said("failed: the file could not be read while staging"));
    CHECK(recorded_count == 1u);
    CHECK(recorded[0].event == CRUX_UPDATE_MANAGEMENT_EVENT_FAILED);
    CHECK(recorded[0].reason == CRUX_UPDATE_ERR_SOURCE);
    expect_all_transfers_closed();
}

#if defined(UPDATE_COMMANDS_COUNTER)
static void a_store_refusal_after_a_failed_attempt_is_a_refusal(void)
{
    to_failed();
    medium_counter_set(MEDIUM_COUNTER_IO, 0u);
    CHECK(run("update apply images " IMAGE_FILE) == 1);
    CHECK(said(TEXT_COUNTER_STORE_REFUSAL));
    CHECK(!said("failed:"));
    CHECK(status_now().state == CRUX_UPDATE_STATE_FAILED);
    CHECK(recorded_count == 1u);
    CHECK(recorded[0].event == CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED);
    CHECK(recorded[0].reason == CRUX_UPDATE_ERR_COUNTER_IO);
    expect_all_transfers_closed();
}

static void a_store_failure_stays_a_failure_when_another_session_acknowledges_it(void)
{
    start_everything(false);
    grant_operator();
    medium_counter_set(MEDIUM_COUNTER_EMPTY, 0u);
    CHECK(crux_update_start(&medium_config) == CRUX_UPDATE_OK);
    put_image(1, 1, 0);
    medium_counter_fail_next_store(true);
    acknowledge_at_close = true;
    CHECK(run("update apply images " IMAGE_FILE) == 1);
    CHECK(!acknowledge_at_close);
    CHECK(status_now().state == CRUX_UPDATE_STATE_IDLE);
    CHECK(said(TEXT_COUNTER_STORE_FAILURE));
    expect_slot_and_record_untouched();
    CHECK(status_now().stored_minimum_behind);
    CHECK(run("update status") == 0);
    CHECK(said("note: the stored security counter minimum is not yet written"));
    CHECK(recorded_count == 1u);
    CHECK(recorded[0].event == CRUX_UPDATE_MANAGEMENT_EVENT_FAILED);
    CHECK(recorded[0].reason == CRUX_UPDATE_ERR_COUNTER_IO);
    expect_all_transfers_closed();
}

/* An image with no counter entry gets the same words as one whose counter is too low. */
static void an_image_without_a_counter_is_refused_with_the_counter_words(void)
{
    start_everything(false);
    grant_operator();
    medium_counter_set(MEDIUM_COUNTER_OK, 1u);
    CHECK(crux_update_start(&medium_config) == CRUX_UPDATE_OK);
    medium_image_spec_t spec = medium_image_default(1, 1, 0);
    spec.counter_entry = MEDIUM_COUNTER_ENTRY_NONE;
    put_file(IMAGE_FILE, image, build(&spec));
    CHECK(run("update apply images " IMAGE_FILE) == 1);
    CHECK(said(TEXT_COUNTER));
    CHECK(recorded_count == 1u);
    CHECK(recorded[0].event == CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED);
    CHECK(recorded[0].reason == CRUX_UPDATE_ERR_COUNTER);
    expect_slot_and_record_untouched();
}

static void status_notes_a_stored_minimum_that_was_not_valid(void)
{
    start_everything(false);
    grant_operator();
    medium_counter_set(MEDIUM_COUNTER_CORRUPT, 1u);
    CHECK(crux_update_start(&medium_config) == CRUX_UPDATE_OK);
    put_image(1, 1, 0);
    (void)run("update apply images " IMAGE_FILE);
    CHECK(status_now().stored_minimum_reset);
    CHECK(run("update status") == 0);
    CHECK(said("note: the stored security counter minimum was not valid at this boot"));
}
#endif

/* ---- criterion 8: a session that ends during an apply is still named --------------------------
 */

static crux_update_state_t end_in_phase;

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the progress port fixes this signature
static void end_the_session_in_phase(crux_update_state_t phase, uint32_t done, uint32_t total)
{
    (void)done;
    (void)total;
    if (phase == end_in_phase && !session_ended) {
        end_the_session();
    }
}

static void expect_named_record(crux_update_management_event_t event, crux_update_result_t reason)
{
    CHECK(recorded_count == 1u);
    CHECK(recorded[0].event == event);
    CHECK(recorded[0].reason == reason);
    CHECK(strcmp(recorded[0].user, "alice") == 0);
    CHECK(recorded[0].session.value == CLI_FAKE_ACCESS_SESSION.value);
}

static void a_session_that_ends_during_the_write_is_still_named(void)
{
    start_everything(true);
    grant_operator();
    put_image(1, 1, 0);
    end_in_phase = CRUX_UPDATE_STATE_BODY_WRITTEN;
    medium_set_progress_hook(end_the_session_in_phase);
    run_while_the_session_ends("update apply images " IMAGE_FILE);
    /* The File service refuses the reads of an ended session, so the attempt fails. */
    CHECK(status_now().state == CRUX_UPDATE_STATE_FAILED);
    expect_named_record(CRUX_UPDATE_MANAGEMENT_EVENT_FAILED, CRUX_UPDATE_ERR_SOURCE);
    expect_all_transfers_closed();
}

static void a_session_that_ends_during_the_read_back_is_still_named(void)
{
    start_everything(true);
    grant_operator();
    put_image(1, 1, 0);
    end_in_phase = CRUX_UPDATE_STATE_VERIFIED;
    medium_set_progress_hook(end_the_session_in_phase);
    run_while_the_session_ends("update apply images " IMAGE_FILE);
    /* No read is left to refuse, so the attempt ends as for a session that lasts. */
    CHECK(status_now().state == CRUX_UPDATE_STATE_WAITING_RESET);
    expect_named_record(CRUX_UPDATE_MANAGEMENT_EVENT_REQUESTED, CRUX_UPDATE_OK);
    CHECK(strcmp(recorded[0].source, "images") == 0);
    expect_all_transfers_closed();
}

/* ---- criterion 6: a second session during an attempt ------------------------------------------
 */

static pthread_mutex_t gate_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t gate_changed = PTHREAD_COND_INITIALIZER;
static bool inside, released, hook_used;
static cli_fake_t first_fake;
static crux_cli_context_t first_context;
static int first_status;
static crux_cli_result_t first_result;

static bool wait_for(const bool *flag)
{
    struct timespec deadline;
    (void)clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_sec += 10;
    int error = 0;
    pthread_mutex_lock(&gate_lock);
    while (!*flag && error != ETIMEDOUT) {
        error = pthread_cond_timedwait(&gate_changed, &gate_lock, &deadline);
    }
    bool seen = *flag;
    pthread_mutex_unlock(&gate_lock);
    return seen;
}

static void set_flag(bool *flag)
{
    pthread_mutex_lock(&gate_lock);
    *flag = true;
    pthread_cond_broadcast(&gate_changed);
    pthread_mutex_unlock(&gate_lock);
}

/* Holds the attempt during its body write until the second session has run its commands. */
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the progress port fixes this signature
static void hold_in_body_write(crux_update_state_t phase, uint32_t done, uint32_t total)
{
    (void)done;
    (void)total;
    if (phase == CRUX_UPDATE_STATE_BODY_WRITTEN && !hook_used) {
        hook_used = true;
        set_flag(&inside);
        (void)wait_for(&released);
    }
}

static void *first_session(void *unused)
{
    (void)unused;
    static const char line[] = "update apply images " IMAGE_FILE;
    crux_cli_io_t io = cli_fake_io(&first_fake, false);
    first_result =
        crux_cli_exec(&first_context, &io, CRUX_ACCESS_CHANNEL_SSH,
                      (crux_access_session_t){0x1111u}, line, sizeof(line) - 1u, &first_status);
    return NULL;
}

static void start_held_attempt(pthread_t *thread)
{
    start_everything(true);
    grant_operator();
    put_image(1, 1, 0);
    cli_fake_reset(&first_fake);
    inside = released = hook_used = false;
    medium_set_progress_hook(hold_in_body_write);
    CHECK(pthread_create(thread, NULL, first_session, NULL) == 0);
    CHECK(wait_for(&inside));
}

static void a_second_session_reads_the_status_and_cancels(void)
{
    pthread_t thread;
    start_held_attempt(&thread);

    /* The second session, on the test's own context. */
    CHECK(run("update status") == 0);
    CHECK(said("state: "));
    CHECK(!said("state: idle\n"));
    CHECK(said("progress: "));
    CHECK(run("update confirm") == 1);
    CHECK(said("busy: an update command is running, try again"));
    CHECK(run("update acknowledge") == 1);
    CHECK(said("busy: an update command is running, try again"));
    CHECK(run("update apply images " IMAGE_FILE) == 1);
    CHECK(said("busy: an update command is running, or a test boot is already requested"));
    CHECK(transfers_open == 1); /* Only the first session's file is open now. */
    CHECK(run("update cancel") == 0);
    /* The agent may already be past its last cancel point, so the answer promises nothing. */
    CHECK(said("cancel requested: check 'update status' for the result\n"));
    CHECK(!said("stops before the test boot"));

    set_flag(&released);
    CHECK(pthread_join(thread, NULL) == 0);
    CHECK(first_result == CRUX_CLI_OK);
    CHECK(first_status == 1);
    CHECK(strstr(first_fake.output, "cancelled: the attempt stopped before the test boot") != NULL);
    crux_update_status_t status = status_now();
    CHECK(status.state == CRUX_UPDATE_STATE_FAILED);
    CHECK(status.last_result == CRUX_UPDATE_ERR_CANCELLED);
    CHECK(medium_slot_state(1) != CRUX_IMAGE_SLOT_PENDING_TEST);
    expect_all_transfers_closed();

    /* Busy refusals of the second session's confirm, acknowledge and apply, its cancel, and the
     * end of the first apply. */
    unsigned refused = 0, cancelled = 0, failed = 0;
    for (unsigned i = 0; i < recorded_count; ++i) {
        refused += recorded[i].event == CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED &&
                   recorded[i].reason == CRUX_UPDATE_ERR_BUSY &&
                   recorded[i].session.value == CLI_FAKE_ACCESS_SESSION.value;
        cancelled += recorded[i].event == CRUX_UPDATE_MANAGEMENT_EVENT_CANCELLED &&
                     recorded[i].session.value == CLI_FAKE_ACCESS_SESSION.value;
        failed += recorded[i].event == CRUX_UPDATE_MANAGEMENT_EVENT_FAILED &&
                  recorded[i].reason == CRUX_UPDATE_ERR_CANCELLED &&
                  recorded[i].session.value == 0x1111u;
    }
    CHECK(recorded_count == 5u && refused == 3u && cancelled == 1u && failed == 1u);
}

/* ---- which progress calls are also the console thread's ----------------------------------------
 */

static unsigned console_calls, other_calls;

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the progress port fixes this signature
static void note_console(crux_update_state_t phase, uint32_t done, uint32_t total)
{
    (void)phase;
    (void)done;
    (void)total;
    if (crux_update_management_on_console()) {
        ++console_calls;
    } else {
        ++other_calls;
    }
}

/* Runs one line on @p channel, which must reach the agent, and checks that each of its progress
 * calls is the console thread's exactly when the channel is serial. */
static void expect_console_calls(const char *line, crux_access_channel_t channel)
{
    console_calls = other_calls = 0;
    medium_set_progress_hook(note_console);
    own_channel = channel;
    CHECK(run(line) == 0);
    own_channel = CRUX_ACCESS_CHANNEL_SSH;
    if (channel == CRUX_ACCESS_CHANNEL_SERIAL) {
        CHECK(console_calls > 0u && other_calls == 0u);
    } else {
        CHECK(console_calls == 0u && other_calls > 0u);
    }
    CHECK(!crux_update_management_on_console());
}

static void expect_console_calls_of_every_command(crux_access_channel_t channel)
{
    start_everything(true);
    grant_operator();
    put_image(1, 1, 0);
    expect_console_calls("update apply images " IMAGE_FILE, channel);
    medium_reboot();
    CHECK(crux_update_start(&medium_config) == CRUX_UPDATE_OK);
    expect_console_calls("update confirm", channel);
    expect_console_calls("update acknowledge", channel);
}

static void a_serial_command_reports_the_console(void)
{
    expect_console_calls_of_every_command(CRUX_ACCESS_CHANNEL_SERIAL);
}

static void an_ssh_command_does_not_report_the_console(void)
{
    expect_console_calls_of_every_command(CRUX_ACCESS_CHANNEL_SSH);
}

/* A serial command that the agent refuses leaves the running attempt of another session as it is.
 */
static void a_refused_serial_command_does_not_claim_the_attempt(void)
{
    pthread_t thread;
    start_held_attempt(&thread);
    own_channel = CRUX_ACCESS_CHANNEL_SERIAL;
    CHECK(run("update confirm") == 1);
    CHECK(said("busy: an update command is running, try again"));
    own_channel = CRUX_ACCESS_CHANNEL_SSH;
    console_calls = other_calls = 0;
    medium_set_progress_hook(note_console);
    set_flag(&released);
    CHECK(pthread_join(thread, NULL) == 0);
    CHECK(first_status == 0);
    CHECK(console_calls == 0u && other_calls > 0u);
}

static void cancel_with_nothing_running_is_refused(void)
{
    start_everything(true);
    grant_operator();
    CHECK(run("update cancel") == 1);
    CHECK(said("refused: no attempt is running"));
    expect_named_record(CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED, CRUX_UPDATE_ERR_STATE);
}

/* ---- criterion 7 -------------------------------------------------------------------------------
 */

static void to_testing(void)
{
    start_everything(true);
    grant_operator();
    put_image(1, 1, 0);
    CHECK(run("update apply images " IMAGE_FILE) == 0);
    medium_reboot();
    CHECK(crux_update_start(&medium_config) == CRUX_UPDATE_OK);
    CHECK(status_now().state == CRUX_UPDATE_STATE_TESTING);
    recorded_count = 0;
}

static void confirm_and_acknowledge_follow_the_agent(void)
{
    to_testing();
    CHECK(run("update status") == 0);
    CHECK(said("state: testing\n"));
    CHECK(said("outcome: testing\n"));
    CHECK(said("attempt: version 1.1.0\n"));
    CHECK(run("update acknowledge") == 1);
    CHECK(said("refused: there is no outcome to acknowledge"));
    CHECK(recorded_count == 1u);
    expect_record_at(0u, CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED, CRUX_UPDATE_ERR_STATE);
    CHECK(run("update confirm") == 0);
    CHECK(said("running image confirmed"));
    CHECK(status_now().state == CRUX_UPDATE_STATE_OUTCOME);
    CHECK(recorded_count == 2u);
    expect_record_at(1u, CRUX_UPDATE_MANAGEMENT_EVENT_CONFIRMED, CRUX_UPDATE_OK);
    CHECK(run("update status") == 0);
    CHECK(said("outcome: confirmed\n"));
    CHECK(run("update confirm") == 1);
    CHECK(said("refused: no image is on trial"));
    CHECK(recorded_count == 3u);
    expect_record_at(2u, CRUX_UPDATE_MANAGEMENT_EVENT_REFUSED, CRUX_UPDATE_ERR_STATE);
    CHECK(run("update acknowledge") == 0);
    CHECK(said("outcome acknowledged"));
    CHECK(status_now().state == CRUX_UPDATE_STATE_IDLE);
    CHECK(run("update status") == 0);
    CHECK(said("state: idle\n"));
    /* The acknowledge clears the only stored trace of the outcome, so it leaves a record. */
    CHECK(recorded_count == 4u);
    expect_record_at(3u, CRUX_UPDATE_MANAGEMENT_EVENT_ACKNOWLEDGED, CRUX_UPDATE_OK);
}

static void a_failed_confirm_keeps_the_trial(void)
{
    to_testing();
    /* The confirm's write of the image state contract fails with an I/O error. */
    image_state_host_fail_nth_write(1);
    CHECK(run("update confirm") == 1);
    CHECK(said("failed: the confirmation could not be written, run the command again"));
    CHECK(status_now().state == CRUX_UPDATE_STATE_TESTING);
    CHECK(recorded_count == 1u);
    CHECK(recorded[0].event == CRUX_UPDATE_MANAGEMENT_EVENT_FAILED);
    CHECK(recorded[0].reason == CRUX_UPDATE_ERR_IO);
}

static void a_failed_clear_keeps_the_outcome(void)
{
    to_testing();
    CHECK(run("update confirm") == 0);
    recorded_count = 0;
    medium_record_fail_next_clear(true);
    CHECK(run("update acknowledge") == 1);
    CHECK(said("failed: the attempt record could not be cleared, run the command again"));
    CHECK(status_now().state == CRUX_UPDATE_STATE_OUTCOME);
    expect_named_record(CRUX_UPDATE_MANAGEMENT_EVENT_FAILED, CRUX_UPDATE_ERR_RECORD);
}

static void a_failed_attempt_is_acknowledged(void)
{
    start_everything(true);
    grant_operator();
    put_image(1, 1, 0);
    medium_record_fail_next_store(true);
    CHECK(run("update apply images " IMAGE_FILE) == 1);
    CHECK(said("failed: the attempt record could not be stored"));
    CHECK(status_now().state == CRUX_UPDATE_STATE_FAILED);
    CHECK(run("update status") == 0);
    CHECK(said("state: failed\n"));
    CHECK(said("last result: record\n"));
    recorded_count = 0;
    CHECK(run("update acknowledge") == 0);
    CHECK(status_now().state == CRUX_UPDATE_STATE_IDLE);
    expect_named_record(CRUX_UPDATE_MANAGEMENT_EVENT_ACKNOWLEDGED, CRUX_UPDATE_OK);
    expect_all_transfers_closed();
}

/* ---- runner -------------------------------------------------------------------------------------
 */

static unsigned cases_run, cases_failed;

static void run_case(const char *name, void (*body)(void))
{
    int status = 0;
    fflush(NULL);
    pid_t child = fork();
    if (child == 0) {
        (void)alarm(30u); /* A case that hangs ends as a failed case, not as a stuck suite. */
        body();
        fflush(NULL);
        crux_test_child_exit(cli_test_failures == 0 ? 0 : 1);
    }
    waitpid(child, &status, 0);
    ++cases_run;
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        printf("CASE FAILED: %s (status %d)\n", name, status);
        ++cases_failed;
    }
}

int main(void)
{
    (void)setvbuf(stdout, NULL, _IOLBF, 0);
    run_case("the table is what the registry takes", the_table_is_what_the_registry_takes);
    run_case("apply stages a valid image and asks for a test boot",
             apply_stages_a_valid_image_and_asks_for_a_test_boot);
    run_case("apply works on serial too", apply_works_on_serial_too);
    run_case("without the permission the command is hidden",
             without_the_permission_the_command_is_hidden);
    run_case("the commands check the permission themselves",
             the_commands_check_the_permission_themselves);
    run_case("an area the session may not see is refused by the File service",
             an_area_the_session_may_not_see_is_refused_by_the_file_service);
    run_case("an area the session may only write is refused the same way",
             an_area_the_session_may_only_write_is_refused_the_same_way);
    for (open_refusal_row = 0; open_refusal_row < sizeof(open_refusals) / sizeof(open_refusals[0]);
         ++open_refusal_row) {
        char name[96];
        (void)snprintf(name, sizeof(name),
                       "a file that cannot be opened is refused and recorded: %s",
                       open_refusals[open_refusal_row].line);
        run_case(name, a_file_that_cannot_be_opened_is_refused_and_recorded);
    }
    run_case("a session that ends before the open is still named",
             a_session_that_ends_before_the_open_is_still_named);
    run_case("each refusal has its own words", each_refusal_has_its_own_words);
#if defined(UPDATE_COMMANDS_COUNTER)
    const size_t check_rows = 9u;
#else
    const size_t check_rows = 7u;
#endif
    for (refusal_row = 0; refusal_row < check_rows; ++refusal_row) {
        char name[64];
        (void)snprintf(name, sizeof(name), "refused by its check: %s", refusals[refusal_row].name);
        run_case(name, refused_by_its_check);
    }
    run_case("a bad key-hash entry is refused with words that name it",
             a_bad_key_hash_entry_is_refused_with_words_that_name_it);
    run_case("apply on trial is refused", apply_on_trial_is_refused);
    run_case("apply after a request is busy", apply_after_a_request_is_busy);
    run_case("an agent that has not started says so", an_agent_that_has_not_started_says_so);
    run_case("an empty file is not an image", an_empty_file_is_not_an_image);
    run_case("a file that changes after the check is never requested",
             a_file_that_changes_after_the_check_is_never_requested);
    run_case("a file that cannot be read while staging fails the attempt",
             a_file_that_cannot_be_read_while_staging_fails_the_attempt);
    run_case("a file that cannot be read while checking is refused",
             a_file_that_cannot_be_read_while_checking_is_refused);
    check_read_skip = 0u;
    run_case("a check refusal after a failed attempt is a refusal",
             a_check_refusal_after_a_failed_attempt_is_a_refusal);
    check_read_skip = 6u;
    run_case("a check refusal inside the check pass after a failed attempt is a refusal",
             a_check_refusal_after_a_failed_attempt_is_a_refusal);
    run_case("a failure stays a failure when another session acknowledges it",
             a_failure_stays_a_failure_when_another_session_acknowledges_it);
#if defined(UPDATE_COMMANDS_COUNTER)
    run_case("a store refusal after a failed attempt is a refusal",
             a_store_refusal_after_a_failed_attempt_is_a_refusal);
    run_case("a store failure stays a failure when another session acknowledges it",
             a_store_failure_stays_a_failure_when_another_session_acknowledges_it);
    run_case("an image without a counter is refused with the counter words",
             an_image_without_a_counter_is_refused_with_the_counter_words);
    run_case("status notes a stored minimum that was not valid",
             status_notes_a_stored_minimum_that_was_not_valid);
#endif
    run_case("a session that ends during the write is still named",
             a_session_that_ends_during_the_write_is_still_named);
    run_case("a session that ends during the read-back is still named",
             a_session_that_ends_during_the_read_back_is_still_named);
    run_case("a second session reads the status and cancels",
             a_second_session_reads_the_status_and_cancels);
    run_case("a serial command reports the console", a_serial_command_reports_the_console);
    run_case("an SSH command does not report the console",
             an_ssh_command_does_not_report_the_console);
    run_case("a refused serial command does not claim the attempt",
             a_refused_serial_command_does_not_claim_the_attempt);
    run_case("cancel with nothing running is refused", cancel_with_nothing_running_is_refused);
    run_case("confirm and acknowledge follow the agent", confirm_and_acknowledge_follow_the_agent);
    run_case("a failed confirm keeps the trial", a_failed_confirm_keeps_the_trial);
    run_case("a failed clear keeps the outcome", a_failed_clear_keeps_the_outcome);
    run_case("a failed attempt is acknowledged", a_failed_attempt_is_acknowledged);
    printf("update_agent_management_commands: %u cases, %u failed\n", cases_run, cases_failed);
    return cases_failed == 0 ? 0 : 1;
}
