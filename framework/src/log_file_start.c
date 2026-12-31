/* SPDX-License-Identifier: Apache-2.0 */

#include "log_file_start.h"

#include "storage_port.h"

#include <crux/file.h>
#include <crux/logging.h>
#include <crux/status.h>
#include <crux/system.h>

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#define LOG_TAG "framework"
/* The most of a commit in the first line of a start: enough to find it. */
#define COMMIT_DIGITS 12
/* The room for a name that crux_file_dir_read() needs. */
#define NAME_CAPACITY 64u
/* The most removals that one clear tries: twice the most files that the file log keeps, so that a
 * listing that never ends does not hold the command. */
#define CLEAR_TRIES_MAX 64u

/* One change of an operator at a time, and none once a factory reset has begun. The operators' two
 * command lines and the reboot thread race for it; nobody waits, so it is no lock. */
enum { GATE_FREE = 0, GATE_BUSY, GATE_CLOSED };
static atomic_int gate;

/* The accepted settings, for the status and for a start after a clear. Written by the start and
 * then under the gate. */
static atomic_bool enabled;
static atomic_int level;
/* Why the file log cannot run in this boot, or NULL. Written once, by the start. */
static const char *obstacle;
static char start_text[CRUX_LOG_FILE_START_TEXT_MAX + 1u];

static bool level_valid(const crux_config_value_t *candidate, void *context)
{
    (void)context;
    return candidate->data.u32 >= (uint32_t)CRUX_LOG_ERROR &&
           candidate->data.u32 <= (uint32_t)CRUX_LOG_DEBUG;
}

static const crux_config_spec_t enabled_spec = {
    .key = LOG_FILE_KEY_ENABLED,
    .schema_version = 1u,
    .default_value = {.type = CRUX_CONFIG_BOOL, .data = {.boolean = true}},
};
static const crux_config_spec_t level_spec = {
    .key = LOG_FILE_KEY_LEVEL,
    .schema_version = 1u,
    .default_value = {.type = CRUX_CONFIG_U32, .data = {.u32 = (uint32_t)CRUX_LOG_INFO}},
    .validate = level_valid,
};
static crux_config_param_t enabled_setting;
static crux_config_param_t level_setting;

static void say(crux_log_level_t severity, const char *text)
{
    (void)crux_log_write(severity, LOG_TAG, text);
}

/* Append text, and cut what does not fit. */
static void append(const char *text)
{
    const size_t length = strlen(start_text);

    (void)snprintf(&start_text[length], sizeof start_text - length, "%s", text);
}

/* The flags by their bit in crux_reset_cause_t. */
static void append_causes(uint32_t causes)
{
    static const char *const names[] = {
        "power-on", "pin",      "software", "watchdog",    "debug", "cpu-lockup",
        "hardware", "security", "user",     "temperature", "other",
    };
    const char *separator = " reset ";

    _Static_assert(CRUX_RESET_CAUSE_OTHER == 1u << (sizeof names / sizeof names[0] - 1u),
                   "every reset cause has its name");
    for (size_t bit = 0u; bit < sizeof names / sizeof names[0]; bit++) {
        if ((causes & (1u << bit)) != 0u) {
            append(separator);
            append(names[bit]);
            separator = ",";
        }
    }
    if (causes == 0u) {
        append(" reset unknown");
    }
}

/* Append one commit of the image identity: what stands before the next '-', cut to COMMIT_DIGITS.
 * Returns what follows. */
static const char *append_commit(const char *identity)
{
    const size_t whole = strcspn(identity, "-");
    char commit[COMMIT_DIGITS + 1];

    (void)snprintf(commit, sizeof commit, "%.*s",
                   whole < COMMIT_DIGITS ? (int)whole : COMMIT_DIGITS, identity);
    append(commit);
    return identity[whole] == '-' ? &identity[whole + 1u] : &identity[whole];
}

static void describe(const log_file_boot_t *boot)
{
    (void)snprintf(start_text, sizeof start_text, "boot %lu", (unsigned long)boot->boot_counter);
    if (boot->version != NULL && boot->version[0] != '\0') {
        append(" version ");
        append(boot->version);
    }
    append(" crux ");

    const char *const application = append_commit(boot->image);

    append(" application ");
    (void)append_commit(application);
    append_causes(boot->reset_causes);
}

/* A setting without a saved value has its default, also in an image that saves nothing. Any other
 * failure can hide a value that an operator saved. */
static bool load(crux_config_param_t *setting, const crux_config_spec_t *spec,
                 crux_config_value_t *value)
{
    (void)crux_config_init(setting, spec);

    const crux_config_result_t loaded = crux_config_load(setting);

    if (crux_config_read(setting, value) != CRUX_CONFIG_OK) {
        *value = spec->default_value;
    }
    return loaded == CRUX_CONFIG_OK || loaded == CRUX_CONFIG_DEFAULT_MISSING ||
           loaded == CRUX_CONFIG_ERR_NOT_SUPPORTED;
}

static const char *level_name(crux_log_level_t value)
{
    switch (value) {
    case CRUX_LOG_ERROR:
        return "error";
    case CRUX_LOG_WARN:
        return "warn";
    case CRUX_LOG_DEBUG:
        return "debug";
    case CRUX_LOG_OFF:
    case CRUX_LOG_INFO:
    default:
        return "info";
    }
}

/* Start it when it is on and can run. One that runs already goes on. */
static crux_status_t run(void)
{
    if (!atomic_load(&enabled) || obstacle != NULL) {
        return CRUX_OK;
    }
    const crux_status_t started = crux_log_file_start(STORAGE_PORT_LOGS_ROOT, start_text);

    return started == CRUX_ERR_INVALID_STATE ? CRUX_OK : started;
}

void crux_framework_log_file_start(const log_file_boot_t *boot, bool volume)
{
    char text[CRUX_LOG_TEXT_MAX];
    crux_config_value_t value;
    bool fit = false;

    describe(boot);
    bool settings_read = load(&enabled_setting, &enabled_spec, &value);

    atomic_store(&enabled, value.data.boolean);
    settings_read = load(&level_setting, &level_spec, &value) && settings_read;
    atomic_store(&level, (int)value.data.u32);
    (void)crux_log_file_set_level((crux_log_level_t)value.data.u32);

    obstacle = NULL;
    if (!volume ||
        crux_framework_storage_port_volume_fits(boot->other_max_bytes, &fit) != STORAGE_PORT_OK) {
        /* Not "no volume": the volume can be good after a failure of another part. */
        obstacle = "storage not available";
    } else if (!fit) {
        obstacle = "volume too small";
    }

    const crux_status_t started = run();
    const char *const unread = settings_read ? "" : ": its settings could not be read";

    if (obstacle != NULL) {
        (void)snprintf(text, sizeof text, "file log off: %s", obstacle);
        say(CRUX_LOG_WARN, text);
    } else if (!atomic_load(&enabled)) {
        say(CRUX_LOG_INFO, "file log off: turned off");
    } else if (started != CRUX_OK) {
        (void)snprintf(text, sizeof text, "file log not started result=%d", (int)started);
        say(CRUX_LOG_ERROR, text);
    } else {
        (void)snprintf(text, sizeof text, "file log on level=%s%s",
                       level_name((crux_log_level_t)atomic_load(&level)), unread);
        say(settings_read ? CRUX_LOG_INFO : CRUX_LOG_WARN, text);
    }
}

bool crux_framework_log_file_table(const crux_config_service_entry_t *others, size_t count,
                                   const crux_config_service_entry_t **table, size_t *table_count)
{
    static crux_config_service_entry_t entries[CRUX_CONFIG_SERVICE_MAX] = {
        {&enabled_setting, LOG_FILE_PERMISSION_PRIVATE, LOG_FILE_PERMISSION_PRIVATE, false,
         CRUX_CONFIG_ACTIVATION_APPLICATION},
        {&level_setting, LOG_FILE_PERMISSION_PRIVATE, LOG_FILE_PERMISSION_PRIVATE, false,
         CRUX_CONFIG_ACTIVATION_APPLICATION},
    };

    if (count > (size_t)CRUX_CONFIG_SERVICE_MAX - LOG_FILE_SETTINGS) {
        return false;
    }
    if (count > 0u) {
        (void)memcpy(&entries[LOG_FILE_SETTINGS], others, count * sizeof entries[0]);
    }
    *table = entries;
    *table_count = count + LOG_FILE_SETTINGS;
    return true;
}

static bool gate_take(int next)
{
    int expected = GATE_FREE;

    return atomic_compare_exchange_strong(&gate, &expected, next);
}

/* Give the configuration a new value in memory. Nothing has changed after another result. */
static log_file_result_t accept(const char *key, const crux_config_value_t *value)
{
    switch (crux_config_service_try_update(key, value)) {
    case CRUX_CONFIG_SERVICE_OK:
        return LOG_FILE_DONE;
    case CRUX_CONFIG_SERVICE_ERR_BUSY:
        return LOG_FILE_BUSY;
    default:
        return LOG_FILE_FAILED;
    }
}

/* Save what was accepted. A save writes the unsaved parameters in the order of the table and stops
 * at its first failure. The settings are the first entries, so they are saved when the failure
 * names another parameter. */
static log_file_result_t save(void)
{
    crux_config_service_save_report_t report = {0};
    const crux_config_service_result_t saved = crux_config_service_save_local(&report);

    if (saved == CRUX_CONFIG_SERVICE_OK ||
        (saved == CRUX_CONFIG_SERVICE_ERR_STORE && report.failed_name != NULL &&
         strcmp(report.failed_name, LOG_FILE_KEY_ENABLED) != 0 &&
         strcmp(report.failed_name, LOG_FILE_KEY_LEVEL) != 0)) {
        return LOG_FILE_DONE;
    }
    return LOG_FILE_NOT_SAVED;
}

log_file_result_t crux_framework_log_file_enable(bool wanted)
{
    const crux_config_value_t value = {.type = CRUX_CONFIG_BOOL, .data = {.boolean = wanted}};

    if (!gate_take(GATE_BUSY)) {
        return LOG_FILE_BUSY;
    }
    log_file_result_t result = accept(LOG_FILE_KEY_ENABLED, &value);

    if (result == LOG_FILE_DONE) {
        atomic_store(&enabled, wanted);
        if (!wanted) {
            /* The line that says who asked for it. When the volume takes longer, a write that runs
             * can still bring it, or it waits in RAM for the next start of the file log. */
            crux_framework_log_file_sync();
        }

        const crux_status_t applied = wanted ? run() : crux_log_file_stop();

        result = save();
        if (applied != CRUX_OK) {
            result = LOG_FILE_FAILED;
        }
    }
    atomic_store(&gate, GATE_FREE);
    return result;
}

log_file_result_t crux_framework_log_file_level(crux_log_level_t wanted)
{
    const crux_config_value_t value = {.type = CRUX_CONFIG_U32, .data = {.u32 = (uint32_t)wanted}};

    if (!gate_take(GATE_BUSY)) {
        return LOG_FILE_BUSY;
    }
    log_file_result_t result = accept(LOG_FILE_KEY_LEVEL, &value);

    if (result == LOG_FILE_DONE) {
        atomic_store(&level, (int)wanted);
        (void)crux_log_file_set_level(wanted);
        result = save();
    }
    atomic_store(&gate, GATE_FREE);
    return result;
}

/* The name of the file at this place of the listing, or *end. The listing is closed before the
 * caller removes the file, because a listing is not a snapshot. */
static bool file_at(unsigned int place, char name[NAME_CAPACITY], bool *end)
{
    crux_file_dir_t *dir = NULL;
    crux_file_info_t info;

    if (crux_file_dir_open(STORAGE_PORT_LOGS_ROOT, &dir) != CRUX_FILE_OK) {
        return false;
    }
    crux_file_result_t result = CRUX_FILE_OK;

    *end = false;
    for (unsigned int read = 0u; result == CRUX_FILE_OK && !*end && read <= place; read++) {
        result = crux_file_dir_read(dir, name, NAME_CAPACITY, &info, end);
    }
    return crux_file_dir_close(&dir) == CRUX_FILE_OK && result == CRUX_FILE_OK;
}

/* The root is for the log files alone, so every file in it goes. One that cannot be removed stays
 * in the listing, and the next one is looked for behind it. Done only when the end of the listing
 * was seen and nothing stayed. */
static log_file_result_t remove_files(log_file_cleared_t *cleared)
{
    for (unsigned int tries = 0u; tries <= CLEAR_TRIES_MAX; tries++) {
        char name[NAME_CAPACITY];
        bool end = false;

        if (!file_at(cleared->left, name, &end)) {
            return LOG_FILE_FAILED;
        }
        if (end) {
            return cleared->left == 0u ? LOG_FILE_DONE : LOG_FILE_INCOMPLETE;
        }
        if (tries == CLEAR_TRIES_MAX) {
            break;
        }
        if (crux_file_remove_at(STORAGE_PORT_LOGS_ROOT, name) == CRUX_FILE_OK) {
            cleared->removed++;
        } else {
            cleared->left++;
        }
    }
    return LOG_FILE_INCOMPLETE;
}

log_file_result_t crux_framework_log_file_clear(log_file_cleared_t *cleared)
{
    *cleared = (log_file_cleared_t){0};
    if (!gate_take(GATE_BUSY)) {
        return LOG_FILE_BUSY;
    }
    log_file_result_t result = LOG_FILE_FAILED;

    if (crux_log_file_stop() == CRUX_OK) {
        /* The lines that a reset would keep too, or the next start writes them to a file. */
        const bool erased = crux_log_file_erase_kept() == CRUX_OK;

        result = remove_files(cleared);
        result = erased ? result : LOG_FILE_FAILED;
    }
    if (run() != CRUX_OK) {
        result = LOG_FILE_FAILED;
    }
    atomic_store(&gate, GATE_FREE);
    return result;
}

void crux_framework_log_file_state(log_file_state_t *state)
{
    *state = (log_file_state_t){
        .enabled = atomic_load(&enabled),
        .level = (crux_log_level_t)atomic_load(&level),
        .obstacle = obstacle,
    };
    (void)crux_log_file_get_status(&state->log);
}

bool crux_framework_log_file_close(void)
{
    if (!gate_take(GATE_CLOSED) && atomic_load(&gate) != GATE_CLOSED) {
        return false;
    }
    /* crux_log_file_stop() waits for a running write without a limit, so wait here first. After any
     * other answer a write has just ended or none runs, and the stop finds the file log idle. A
     * write that starts to hang between the two calls is left to the watchdog, and nothing has been
     * removed then either. */
    if (crux_log_file_sync(LOG_FILE_CLOSE_MS) == CRUX_ERR_TIMEOUT) {
        return false;
    }
    return crux_log_file_stop() == CRUX_OK;
}

void crux_framework_log_file_sync(void)
{
    (void)crux_log_file_sync(LOG_FILE_SYNC_MS);
}
