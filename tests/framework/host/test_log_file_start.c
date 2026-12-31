/* SPDX-License-Identifier: Apache-2.0 */

/* The file log in the framework (framework/src/log_file_start.h): when it runs, the first line of a
 * start, the two settings, the clear, and the end before a factory reset. The file log itself, the
 * configuration, Crux File and the volume are fakes. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "log_file_start.h"
#include "storage_port.h"

#include <crux/file.h>
#include <crux/logging.h>
#include <crux/system.h>

static int failures;
static int checks;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        checks++;                                                                                  \
        if (!(condition)) {                                                                        \
            failures++;                                                                            \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                            \
        }                                                                                          \
    } while (0)

#define FILES_MAX 4u
#define LOGS ((uint64_t)CONFIG_CRUX_LOG_FILE_FILES * CONFIG_CRUX_LOG_FILE_FILE_BYTES)

static struct {
    /* the volume */
    storage_port_status_t volume;
    uint64_t volume_bytes;
    /* the stored settings */
    crux_config_result_t load_enabled;
    crux_config_result_t load_level;
    bool stored_enabled;
    uint32_t stored_level;
    /* the configuration service */
    crux_config_service_result_t update;
    crux_config_service_result_t save;
    const char *save_failed_name;
    uint32_t updated_level;
    int saves;
    bool updated_enabled;
    /* the file log */
    bool running;
    int starts;
    int stops;
    int erased;
    crux_status_t erase;
    char start_text[CRUX_LOG_FILE_START_TEXT_MAX + 1];
    crux_file_root_t root;
    crux_log_level_t level;
    uint32_t sync_ms;
    int syncs_at_stop;
    void (*during_stop)(void);
    /* the root */
    crux_file_result_t open;
    bool present[FILES_MAX];
    bool held[FILES_MAX];
    bool endless;     /* a removed file comes back */
    bool write_hangs; /* a stop would then wait for ever */
    size_t position;
    int listings;
    int listings_opened;
    int removals_while_running;
    int syncs; /* of the file log */
    /* the log */
    crux_log_level_t line_level;
    char line[CRUX_LOG_TEXT_MAX + 1];
} fake;

storage_port_status_t crux_framework_storage_port_volume_fits(unsigned long long other_bytes,
                                                              _Bool *fit)
{
    if (fake.volume == STORAGE_PORT_OK) {
        *fit = fake.volume_bytes >= LOGS + other_bytes;
    }
    return fake.volume;
}

crux_config_result_t crux_config_init(crux_config_param_t *parameter,
                                      const crux_config_spec_t *spec)
{
    parameter->spec = spec;
    parameter->value = spec->default_value;
    return CRUX_CONFIG_OK;
}

const char *crux_config_key(const crux_config_param_t *parameter)
{
    return parameter->spec->key;
}

crux_config_result_t crux_config_load(crux_config_param_t *parameter)
{
    if (strcmp(parameter->spec->key, "log.file.enabled") == 0) {
        if (fake.load_enabled == CRUX_CONFIG_OK) {
            parameter->value.data.boolean = fake.stored_enabled;
        }
        return fake.load_enabled;
    }
    CHECK(strcmp(parameter->spec->key, "log.file.level") == 0);
    if (fake.load_level == CRUX_CONFIG_OK) {
        parameter->value.data.u32 = fake.stored_level;
        CHECK(parameter->spec->validate(&parameter->value, parameter->spec->validation_context));
    }
    return fake.load_level;
}

crux_config_result_t crux_config_read(const crux_config_param_t *parameter,
                                      crux_config_value_t *out)
{
    *out = parameter->value;
    return CRUX_CONFIG_OK;
}

crux_config_service_result_t crux_config_service_try_update(const char *name,
                                                            const crux_config_value_t *candidate)
{
    if (fake.update != CRUX_CONFIG_SERVICE_OK) {
        return fake.update;
    }
    if (strcmp(name, "log.file.enabled") == 0) {
        CHECK(candidate->type == CRUX_CONFIG_BOOL);
        fake.updated_enabled = candidate->data.boolean;
    } else {
        CHECK(strcmp(name, "log.file.level") == 0 && candidate->type == CRUX_CONFIG_U32);
        fake.updated_level = candidate->data.u32;
    }
    return CRUX_CONFIG_SERVICE_OK;
}

crux_config_service_result_t
crux_config_service_save_local(crux_config_service_save_report_t *report)
{
    fake.saves++;
    *report = (crux_config_service_save_report_t){.failed_name = fake.save_failed_name};
    return fake.save;
}

crux_status_t crux_log_file_start(crux_file_root_t root, const char *start_text)
{
    CHECK(strlen(start_text) <= CRUX_LOG_FILE_START_TEXT_MAX);
    if (fake.running) {
        return CRUX_ERR_INVALID_STATE;
    }
    fake.starts++;
    fake.running = true;
    fake.root = root;
    (void)snprintf(fake.start_text, sizeof fake.start_text, "%s", start_text);
    return CRUX_OK;
}

crux_status_t crux_log_file_stop(void)
{
    CHECK(!fake.write_hangs);
    fake.stops++;
    fake.syncs_at_stop = fake.syncs;
    fake.running = false;
    if (fake.during_stop != NULL) {
        fake.during_stop();
    }
    return CRUX_OK;
}

/* Refused while it runs, as the real one. */
crux_status_t crux_log_file_erase_kept(void)
{
    if (fake.running) {
        return CRUX_ERR_INVALID_STATE;
    }
    fake.erased++;
    return fake.erase;
}

crux_status_t crux_log_file_sync(uint32_t timeout_ms)
{
    fake.syncs++;
    fake.sync_ms = timeout_ms;
    if (!fake.running) {
        return CRUX_ERR_NOT_READY;
    }
    return fake.write_hangs ? CRUX_ERR_TIMEOUT : CRUX_OK;
}

crux_status_t crux_log_file_set_level(crux_log_level_t maximum_level)
{
    fake.level = maximum_level;
    return CRUX_OK;
}

crux_status_t crux_log_file_get_status(crux_log_file_status_t *out)
{
    *out = (crux_log_file_status_t){
        .state = fake.running ? CRUX_LOG_FILE_RUNNING : CRUX_LOG_FILE_OFF, .messages_dropped = 3u};
    return CRUX_OK;
}

crux_file_result_t crux_file_dir_open(crux_file_root_t root, crux_file_dir_t **out)
{
    CHECK(root == STORAGE_PORT_LOGS_ROOT);
    if (fake.open == CRUX_FILE_OK) {
        fake.listings++;
        fake.listings_opened++;
        fake.position = 0u;
        *out = (crux_file_dir_t *)&fake;
    }
    return fake.open;
}

crux_file_result_t crux_file_dir_read(crux_file_dir_t *dir, char *name, size_t size,
                                      crux_file_info_t *info, bool *end)
{
    CHECK(dir == (crux_file_dir_t *)&fake && size >= 64u);
    while (fake.position < FILES_MAX && !fake.present[fake.position]) {
        fake.position++;
    }
    *end = fake.position == FILES_MAX;
    if (!*end) {
        (void)snprintf(name, size, "log-000000000%u.log", (unsigned int)fake.position);
        info->size = 1000u;
        fake.position++;
    }
    return CRUX_FILE_OK;
}

crux_file_result_t crux_file_dir_close(crux_file_dir_t **dir)
{
    *dir = NULL;
    fake.listings--;
    return CRUX_FILE_OK;
}

crux_file_result_t crux_file_remove_at(crux_file_root_t root, const char *name)
{
    unsigned int number = FILES_MAX;

    CHECK(root == STORAGE_PORT_LOGS_ROOT);
    CHECK(fake.listings == 0); /* a listing is not a snapshot */
    if (fake.running) {
        fake.removals_while_running++;
    }
    CHECK(sscanf(name, "log-%10u.log", &number) == 1 && number < FILES_MAX);
    if (number >= FILES_MAX || fake.held[number]) {
        return CRUX_FILE_ERR_INVALID_STATE;
    }
    fake.present[number] = fake.endless;
    return CRUX_FILE_OK;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the contract fixes this signature.
crux_status_t crux_log_write(crux_log_level_t level, const char *tag, const char *text)
{
    (void)tag;
    fake.line_level = level;
    (void)snprintf(fake.line, sizeof fake.line, "%s", text);
    return CRUX_OK;
}

#define IMAGE                                                                                      \
    "0123456789abcdef0123456789abcdef01234567-fedcba9876543210fedcba9876543210fedcba98-"           \
    "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff"
#define OTHERS 1000u

static log_file_boot_t boot_of(uint32_t causes)
{
    return (log_file_boot_t){
        .boot_counter = 12u, .image = IMAGE, .reset_causes = causes, .other_max_bytes = OTHERS};
}

/* A program that has not started: a volume of just the size that is needed, and nothing stored. */
static void blank(void)
{
    memset(&fake, 0, sizeof fake);
    fake.volume_bytes = OTHERS + LOGS;
    fake.load_enabled = CRUX_CONFIG_DEFAULT_MISSING;
    fake.load_level = CRUX_CONFIG_DEFAULT_MISSING;
}

static void start(void)
{
    const log_file_boot_t boot = boot_of(CRUX_RESET_CAUSE_POR);

    crux_framework_log_file_start(&boot, true);
}

static const char *obstacle(void)
{
    log_file_state_t state;

    crux_framework_log_file_state(&state);
    return state.obstacle;
}

static void it_runs_by_default_at_level_info(void)
{
    log_file_state_t state;

    blank();
    start();
    CHECK(fake.running && fake.root == STORAGE_PORT_LOGS_ROOT);
    CHECK(fake.level == CRUX_LOG_INFO);
    CHECK(fake.line_level == CRUX_LOG_INFO);
    CHECK(strcmp(fake.line, "file log on level=info") == 0);
    crux_framework_log_file_state(&state);
    CHECK(state.enabled && state.level == CRUX_LOG_INFO && state.obstacle == NULL);
    CHECK(state.log.state == CRUX_LOG_FILE_RUNNING && state.log.messages_dropped == 3u);
}

static void the_first_line_names_the_boot_the_image_and_the_cause(void)
{
    log_file_boot_t boot = boot_of(CRUX_RESET_CAUSE_POR);

    blank();
    crux_framework_log_file_start(&boot, true);
    CHECK(strcmp(fake.start_text,
                 "boot 12 crux 0123456789ab application fedcba987654 reset power-on") == 0);

    boot = boot_of(CRUX_RESET_CAUSE_PIN | CRUX_RESET_CAUSE_SOFTWARE | CRUX_RESET_CAUSE_OTHER);
    boot.version = "1.2.3+4";
    blank();
    crux_framework_log_file_start(&boot, true);
    CHECK(strcmp(fake.start_text, "boot 12 version 1.2.3+4 crux 0123456789ab application "
                                  "fedcba987654 reset pin,software,other") == 0);

    boot = boot_of(0u);
    boot.image = "unknown-unknown-00112233";
    blank();
    crux_framework_log_file_start(&boot, true);
    CHECK(strcmp(fake.start_text, "boot 12 crux unknown application unknown reset unknown") == 0);
}

/* The text has a limit, and a long version and every cause go past it. */
static void a_first_line_that_is_too_long_is_cut(void)
{
    log_file_boot_t boot = boot_of(UINT32_MAX);

    boot.version = "255.255.65535+4294967295";
    blank();
    crux_framework_log_file_start(&boot, true);
    CHECK(fake.running);
    CHECK(strlen(fake.start_text) == CRUX_LOG_FILE_START_TEXT_MAX);
}

static void the_stored_settings_apply(void)
{
    blank();
    fake.load_level = CRUX_CONFIG_OK;
    fake.stored_level = CRUX_LOG_DEBUG;
    start();
    CHECK(fake.running && fake.level == CRUX_LOG_DEBUG);
    CHECK(strcmp(fake.line, "file log on level=debug") == 0);

    blank();
    fake.load_enabled = CRUX_CONFIG_OK;
    fake.stored_enabled = false;
    start();
    CHECK(!fake.running && fake.starts == 0);
    CHECK(fake.line_level == CRUX_LOG_INFO && strcmp(fake.line, "file log off: turned off") == 0);
    CHECK(obstacle() == NULL);
}

/* A record that cannot be read could be an opt-out, and the operator should hear of it. */
static void settings_that_cannot_be_read_leave_the_default_and_a_warning(void)
{
    blank();
    fake.load_enabled = CRUX_CONFIG_DEFAULT_REJECTED;
    start();
    CHECK(fake.running);
    CHECK(fake.line_level == CRUX_LOG_WARN);
    CHECK(strcmp(fake.line, "file log on level=info: its settings could not be read") == 0);
}

static void a_volume_that_is_too_small_keeps_it_off(void)
{
    blank();
    fake.volume_bytes--;
    start();
    CHECK(!fake.running && fake.starts == 0);
    CHECK(fake.line_level == CRUX_LOG_WARN);
    CHECK(strcmp(fake.line, "file log off: volume too small") == 0);
    CHECK(obstacle() != NULL && strcmp(obstacle(), "volume too small") == 0);
    /* The setting is saved, for a boot in which there is room. */
    CHECK(crux_framework_log_file_enable(true) == LOG_FILE_DONE);
    CHECK(!fake.running && fake.saves == 1 && fake.updated_enabled);
}

static void without_its_storage_it_stays_off(void)
{
    const log_file_boot_t boot = boot_of(0u);

    blank();
    crux_framework_log_file_start(&boot, false);
    CHECK(!fake.running && strcmp(fake.line, "file log off: storage not available") == 0);
    CHECK(obstacle() != NULL && strcmp(obstacle(), "storage not available") == 0);
    blank();
    fake.volume = STORAGE_PORT_ERR_BIND;
    start();
    CHECK(!fake.running && strcmp(fake.line, "file log off: storage not available") == 0);
}

static void the_settings_come_first_in_the_table_and_no_role_reaches_them(void)
{
    static crux_config_service_entry_t others[CRUX_CONFIG_SERVICE_MAX];
    const crux_config_service_entry_t *table = NULL;
    size_t count = 0u;

    others[0].read_permission = "first";
    blank();
    start();
    CHECK(crux_framework_log_file_table(others, 3u, &table, &count) && count == 5u);
    CHECK(strcmp(crux_config_key(table[0].parameter), "log.file.enabled") == 0);
    CHECK(strcmp(crux_config_key(table[1].parameter), "log.file.level") == 0);
    for (size_t index = 0u; index < LOG_FILE_SETTINGS; index++) {
        CHECK(strcmp(table[index].read_permission, "log.private") == 0);
        CHECK(strcmp(table[index].write_permission, "log.private") == 0);
    }
    CHECK(strcmp(table[2].read_permission, "first") == 0);
    CHECK(crux_framework_log_file_table(NULL, 0u, &table, &count) && count == 2u);
    CHECK(crux_framework_log_file_table(others, CRUX_CONFIG_SERVICE_MAX - 2u, &table, &count));
    CHECK(!crux_framework_log_file_table(others, CRUX_CONFIG_SERVICE_MAX - 1u, &table, &count));
}

static void off_stops_at_once_and_is_saved(void)
{
    blank();
    start();
    CHECK(crux_framework_log_file_enable(false) == LOG_FILE_DONE);
    CHECK(!fake.running && fake.saves == 1 && !fake.updated_enabled);
    CHECK(crux_framework_log_file_enable(true) == LOG_FILE_DONE);
    CHECK(fake.running && fake.saves == 2 && fake.updated_enabled);
    CHECK(strncmp(fake.start_text, "boot 12 ", 8) == 0);
    /* On again changes nothing. */
    CHECK(crux_framework_log_file_enable(true) == LOG_FILE_DONE && fake.running);
}

/* So that the files end with the line that says who asked for it. */
static void off_first_writes_what_waits_for_half_a_second_at_most(void)
{
    blank();
    start();
    CHECK(crux_framework_log_file_enable(false) == LOG_FILE_DONE);
    CHECK(fake.stops == 1 && fake.syncs_at_stop == 1 && fake.sync_ms == 500u);
    CHECK(crux_framework_log_file_enable(true) == LOG_FILE_DONE);
    CHECK(fake.syncs == 1);
    fake.update = CRUX_CONFIG_SERVICE_ERR_BUSY;
    CHECK(crux_framework_log_file_enable(false) == LOG_FILE_BUSY && fake.syncs == 1);
}

static void a_level_applies_at_once_and_is_saved(void)
{
    log_file_state_t state;

    blank();
    start();
    CHECK(crux_framework_log_file_level(CRUX_LOG_WARN) == LOG_FILE_DONE);
    CHECK(fake.level == CRUX_LOG_WARN && fake.updated_level == CRUX_LOG_WARN && fake.saves == 1);
    crux_framework_log_file_state(&state);
    CHECK(state.level == CRUX_LOG_WARN);
}

static void a_change_that_the_configuration_refuses_has_no_effect(void)
{
    blank();
    start();
    fake.update = CRUX_CONFIG_SERVICE_ERR_BUSY;
    CHECK(crux_framework_log_file_enable(false) == LOG_FILE_BUSY);
    CHECK(crux_framework_log_file_level(CRUX_LOG_ERROR) == LOG_FILE_BUSY);
    fake.update = CRUX_CONFIG_SERVICE_ERR_NOT_READY;
    CHECK(crux_framework_log_file_enable(false) == LOG_FILE_FAILED);
    CHECK(fake.running && fake.level == CRUX_LOG_INFO && fake.saves == 0);
}

static void a_change_that_is_not_saved_applies_and_says_so(void)
{
    blank();
    start();
    fake.save = CRUX_CONFIG_SERVICE_ERR_STORE;
    fake.save_failed_name = "log.file.enabled";
    CHECK(crux_framework_log_file_enable(false) == LOG_FILE_NOT_SAVED && !fake.running);
    fake.save_failed_name = "log.file.level";
    CHECK(crux_framework_log_file_level(CRUX_LOG_ERROR) == LOG_FILE_NOT_SAVED);
    CHECK(fake.level == CRUX_LOG_ERROR);
    fake.save = CRUX_CONFIG_SERVICE_ERR_BUSY;
    fake.save_failed_name = NULL;
    CHECK(crux_framework_log_file_enable(true) == LOG_FILE_NOT_SAVED && fake.running);
    /* The settings come first, so the failure of a later parameter came after them. */
    fake.save = CRUX_CONFIG_SERVICE_ERR_STORE;
    fake.save_failed_name = "of the application";
    CHECK(crux_framework_log_file_enable(false) == LOG_FILE_DONE);
}

static void put_files(void)
{
    for (size_t index = 0u; index < FILES_MAX; index++) {
        fake.present[index] = true;
    }
}

static void a_clear_removes_every_file_and_goes_on(void)
{
    log_file_cleared_t cleared = {99u, 99u};

    blank();
    start();
    put_files();
    CHECK(crux_framework_log_file_clear(&cleared) == LOG_FILE_DONE);
    CHECK(cleared.removed == FILES_MAX && cleared.left == 0u);
    CHECK(fake.running && fake.stops == 1 && fake.starts == 2 && fake.removals_while_running == 0);
    CHECK(fake.erased == 1); /* The lines in RAM go with the files. */
    CHECK(fake.saves == 0);
}

static void a_clear_leaves_the_file_of_a_reader_and_says_so(void)
{
    log_file_cleared_t cleared = {0u, 0u};

    blank();
    start();
    put_files();
    fake.held[1] = true;
    CHECK(crux_framework_log_file_clear(&cleared) == LOG_FILE_INCOMPLETE);
    CHECK(cleared.removed == FILES_MAX - 1u && cleared.left == 1u);
    CHECK(fake.present[1] && !fake.present[2] && !fake.present[3] && fake.running);
}

/* A volume that was written elsewhere can hold more files than one clear removes. */
static void a_clear_that_did_not_see_the_end_is_not_done(void)
{
    log_file_cleared_t cleared = {0u, 0u};

    blank();
    start();
    put_files();
    fake.endless = true;
    CHECK(crux_framework_log_file_clear(&cleared) == LOG_FILE_INCOMPLETE);
    CHECK(cleared.removed == 64u && cleared.left == 0u && fake.running);
}

/* The files go all the same. */
static void a_clear_that_cannot_erase_the_kept_lines_says_so(void)
{
    log_file_cleared_t cleared = {0u, 0u};

    blank();
    start();
    put_files();
    fake.erase = CRUX_ERR_IO;
    CHECK(crux_framework_log_file_clear(&cleared) == LOG_FILE_FAILED);
    CHECK(cleared.removed == FILES_MAX && fake.running);
}

/* Also while it is off, which is when an operator wants the old files gone. */
static void a_clear_works_while_it_is_off_and_does_not_turn_it_on(void)
{
    log_file_cleared_t cleared = {0u, 0u};

    blank();
    fake.load_enabled = CRUX_CONFIG_OK;
    start();
    put_files();
    CHECK(crux_framework_log_file_clear(&cleared) == LOG_FILE_DONE);
    CHECK(cleared.removed == FILES_MAX && !fake.running);
    fake.open = CRUX_FILE_ERR_NOT_READY;
    CHECK(crux_framework_log_file_clear(&cleared) == LOG_FILE_FAILED);
    CHECK(cleared.removed == 0u && cleared.left == 0u);
}

static log_file_result_t second_change;
static bool second_close;

static void change_meanwhile(void)
{
    log_file_cleared_t cleared = {0};

    fake.during_stop = NULL;
    second_change = crux_framework_log_file_level(CRUX_LOG_ERROR);
    CHECK(crux_framework_log_file_clear(&cleared) == LOG_FILE_BUSY);
    second_close = crux_framework_log_file_close();
}

/* The serial console and an SSH session can each run a command. */
static void one_change_runs_at_a_time(void)
{
    blank();
    start();
    fake.during_stop = change_meanwhile;
    second_close = true;
    CHECK(crux_framework_log_file_enable(false) == LOG_FILE_DONE);
    CHECK(second_change == LOG_FILE_BUSY && !second_close);
    CHECK(fake.level == CRUX_LOG_INFO);
    CHECK(crux_framework_log_file_enable(true) == LOG_FILE_DONE);
}

static void a_planned_reset_waits_half_a_second_at_most(void)
{
    blank();
    start();
    crux_framework_log_file_sync();
    CHECK(fake.sync_ms == 500u);
}

/* The status is for a volume that hangs too, so it asks the volume for nothing. */
static void the_state_makes_no_file_call(void)
{
    log_file_state_t state;

    blank();
    start();
    fake.write_hangs = true;
    crux_framework_log_file_state(&state);
    CHECK(state.log.state == CRUX_LOG_FILE_RUNNING);
    CHECK(fake.listings_opened == 0 && fake.syncs == 0 && fake.stops == 0);
}

/* The next two are last: a close is for good in this program. The factory reset removes nothing
 * after a false, so the file log need not be stopped. */
static void a_close_with_a_write_that_hangs_says_no_in_time(void)
{
    blank();
    start();
    fake.write_hangs = true;
    CHECK(!crux_framework_log_file_close());
    CHECK(fake.syncs == 1 && fake.sync_ms == 5000u && fake.stops == 0);
}

static void after_a_close_nothing_starts_it_again(void)
{
    log_file_cleared_t cleared = {0};

    blank();
    start();
    CHECK(crux_framework_log_file_close());
    CHECK(!fake.running && fake.erased == 0); /* The factory reset erases the lines in RAM. */
    CHECK(crux_framework_log_file_enable(true) == LOG_FILE_BUSY);
    CHECK(crux_framework_log_file_clear(&cleared) == LOG_FILE_BUSY);
    CHECK(!fake.running && fake.saves == 0);
    CHECK(crux_framework_log_file_close()); /* the operator repeats the factory reset */
}

int main(void)
{
    it_runs_by_default_at_level_info();
    the_first_line_names_the_boot_the_image_and_the_cause();
    a_first_line_that_is_too_long_is_cut();
    the_stored_settings_apply();
    settings_that_cannot_be_read_leave_the_default_and_a_warning();
    a_volume_that_is_too_small_keeps_it_off();
    without_its_storage_it_stays_off();
    the_settings_come_first_in_the_table_and_no_role_reaches_them();
    off_stops_at_once_and_is_saved();
    off_first_writes_what_waits_for_half_a_second_at_most();
    a_level_applies_at_once_and_is_saved();
    a_change_that_the_configuration_refuses_has_no_effect();
    a_change_that_is_not_saved_applies_and_says_so();
    a_clear_removes_every_file_and_goes_on();
    a_clear_leaves_the_file_of_a_reader_and_says_so();
    a_clear_that_did_not_see_the_end_is_not_done();
    a_clear_that_cannot_erase_the_kept_lines_says_so();
    a_clear_works_while_it_is_off_and_does_not_turn_it_on();
    one_change_runs_at_a_time();
    a_planned_reset_waits_half_a_second_at_most();
    the_state_makes_no_file_call();
    a_close_with_a_write_that_hangs_says_no_in_time();
    after_a_close_nothing_starts_it_again();
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
