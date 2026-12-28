/* SPDX-License-Identifier: Apache-2.0 */

/* The start of the file area, against fakes of the Crux File service, the Crux SSH server and
 * Logging. CMakeLists.txt builds one program per image: "alone" has no SSH and starts the area
 * itself (framework/compose/file_area_start.c), "ssh_sftp" starts it through the SSH step
 * (framework/compose/ssh_start.c), "ssh" has no SFTP and so no area, "ssh_sftp_update" has the
 * update commands, whose image starts the area in a step before the SSH step, "alone_log" has
 * the file log, whose files are a second area, and "alone_crash" has the crash records as a third.
 * The start runs once per program, so the first
 * argument picks the scenario of a run. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "file_area_port.h"
#include "storage_port.h"
#ifdef CONFIG_CRUX_FRAMEWORK_SSH
#include "ssh_port.h"
#endif

#include <crux/file.h>
#include <crux/file_service.h>
#include <crux/logging.h>
#include <crux/ssh_zephyr.h>
#include <crux/status.h>

/* The area that the SSH step starts. */
#if defined(CONFIG_CRUX_FRAMEWORK_FILE_AREA) && !defined(CONFIG_CRUX_FRAMEWORK_UPDATE)
#define WITH_AREA true
#else
#define WITH_AREA false
#endif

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

static char calls[64];
static char logged[512];
static const crux_file_service_config_t *given;
static crux_file_service_result_t service_result = CRUX_FILE_SERVICE_OK;
#ifdef CONFIG_CRUX_FRAMEWORK_SSH
static crux_status_t server_result = CRUX_OK;
#endif

static void called(const char *name)
{
    const size_t length = strlen(calls);

    (void)snprintf(&calls[length], sizeof calls - length, "%s ", name);
}

crux_file_service_result_t crux_file_service_start(const crux_file_service_config_t *config)
{
    called("files");
    given = config;
    return service_result;
}

#ifdef CONFIG_CRUX_FRAMEWORK_FILE_AREA
/* The most entries that an area can hold after a start, with any configuration: 1024 files, the top
 * of the range of CONFIG_CRUX_FRAMEWORK_SFTP_MAX_ENTRIES, and the 32 sidecars of the File service,
 * which it does not count when it creates them. */
#define MOST_ENTRIES (1024u + 32u)

/* The directory of the area: how many entries it has, and what opening it, reading the entry after
 * them and closing it give. */
static crux_file_result_t open_result = CRUX_FILE_OK;
static crux_file_result_t end_result = CRUX_FILE_OK;
static crux_file_result_t close_result = CRUX_FILE_OK;
static unsigned int entries_left = 2u;
static unsigned int reads;
static int listings_open;
static char listing;

crux_file_result_t crux_file_dir_open(crux_file_root_t root, crux_file_dir_t **dir)
{
    called("list");
    CHECK(root == STORAGE_PORT_FILES_ROOT);
    CHECK(dir != NULL && *dir == NULL);
    if (open_result == CRUX_FILE_OK) {
        *dir = (crux_file_dir_t *)&listing;
        listings_open++;
    }
    return open_result;
}

crux_file_result_t crux_file_dir_read(crux_file_dir_t *dir, char *name, size_t capacity,
                                      crux_file_info_t *info, bool *end)
{
    CHECK(dir == (crux_file_dir_t *)&listing);
    CHECK(name != NULL && capacity >= 64u && info != NULL);
    reads++;
    *end = false;
    if (entries_left > 0u) {
        entries_left--;
        return CRUX_FILE_OK;
    }
    *end = end_result == CRUX_FILE_OK;
    return end_result;
}

crux_file_result_t crux_file_dir_close(crux_file_dir_t **dir)
{
    CHECK(dir != NULL && *dir == (crux_file_dir_t *)&listing);
    *dir = NULL;
    listings_open--;
    return close_result;
}
#endif

#ifdef CONFIG_CRUX_FRAMEWORK_SSH
crux_status_t crux_ssh_start(void)
{
    called("server");
    return server_result;
}

crux_status_t crux_ssh_stop(void)
{
    called("stop");
    return CRUX_OK;
}

crux_status_t crux_ssh_host_key_fingerprint(char *text, size_t size)
{
    (void)snprintf(text, size, "%s", "SHA256:test");
    return CRUX_OK;
}
#endif

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the contract fixes this signature.
crux_status_t crux_log_write(crux_log_level_t level, const char *tag, const char *text)
{
    const size_t length = strlen(logged);

    (void)snprintf(&logged[length], sizeof logged - length, "%d %s %s\n", (int)level, tag, text);
    return CRUX_OK;
}

#ifdef CONFIG_CRUX_FRAMEWORK_SSH
static bool logged_only(crux_log_level_t level, const char *text)
{
    char line[160];

    (void)snprintf(line, sizeof line, "%d ssh %s\n", (int)level, text);
    return strcmp(logged, line) == 0;
}
#endif

/* The area of the log files: with the file log only, readable with a permission of its own, and
 * writable by nobody through the File service. */
static void check_log_area(void)
{
#ifdef CONFIG_CRUX_FRAMEWORK_LOG_FILE
#ifdef CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_STORE
    CHECK(given->area_count == 3u);
#else
    CHECK(given->area_count == 2u);
#endif
    if (given->area_count < 2u) {
        return;
    }

    const crux_file_area_t *area = &given->areas[1];

    CHECK(strcmp(area->name, "logs") == 0);
    CHECK(area->root == STORAGE_PORT_LOGS_ROOT);
    CHECK(strcmp(area->read_permission, "log.read") == 0);
    CHECK(area->write_permission == NULL);
    CHECK(area->write_modes == 0u);
    CHECK(area->max_file_bytes == 1024u);
    CHECK(area->max_area_bytes == 4096u);
    CHECK(area->max_entries == 4u);
#else
    CHECK(given->area_count == 1u);
#endif
}

/* The area of the crash records: only for a role that manages accounts, and writable by nobody
 * through the File service. */
static void check_crash_area(void)
{
#ifdef CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_STORE
    if (given->area_count != 3u) {
        return;
    }

    const crux_file_area_t *area = &given->areas[2];

    CHECK(strcmp(area->name, "crashes") == 0);
    CHECK(area->root == STORAGE_PORT_CRASHES_ROOT);
    CHECK(strcmp(area->read_permission, "access.manage") == 0);
    CHECK(area->write_permission == NULL);
    CHECK(area->write_modes == 0u);
    CHECK(area->max_file_bytes > 0u && area->max_file_bytes <= INT32_MAX);
    CHECK(area->max_area_bytes > 0u);
    CHECK(area->max_entries == 12u); /* the text and the record of one more than stays */
#endif
}

/* The area of the files: its name, root, permissions, limits and modes, and the roots that no area
 * may use. */
static void check_area(void)
{
    CHECK(given != NULL);
    if (given == NULL) {
        return;
    }
    check_log_area();
    check_crash_area();
    CHECK(given->reserved_root_count == 2u);
    CHECK(given->reserved_roots[0] == STORAGE_PORT_STORE_ROOT_A);
    CHECK(given->reserved_roots[1] == STORAGE_PORT_STORE_ROOT_B);
    CHECK(!given->no_credential_store);

    const crux_file_area_t *area = &given->areas[0];

    CHECK(strcmp(area->name, "files") == 0);
    CHECK(area->root == STORAGE_PORT_FILES_ROOT);
    CHECK(strcmp(area->read_permission, "file.read") == 0);
    CHECK(strcmp(area->write_permission, "file.write") == 0);
    CHECK(area->max_file_bytes == 2048u);
    CHECK(area->max_area_bytes == 8192u);
    CHECK(area->max_entries == 3u);
    CHECK(strcmp(area->partial_suffix, ".filepart") == 0);
    CHECK(area->write_modes == (CRUX_FILE_SERVICE_MANAGED | CRUX_FILE_SERVICE_DIRECT));
}

#ifdef CONFIG_CRUX_FRAMEWORK_SSH
static void test_started(void)
{
    CHECK(crux_framework_ssh_port_start() == SSH_PORT_OK);
    /* The area is ready before the server that serves it. */
    CHECK(strcmp(calls, WITH_AREA ? "files list server " : "server ") == 0);
    CHECK(logged_only(CRUX_LOG_INFO, "ssh started on port 22 host key SHA256:test"));
    CHECK(crux_framework_ssh_port_start() == SSH_PORT_ERR_ALREADY_STARTED);
    CHECK(strcmp(calls, WITH_AREA ? "files list server " : "server ") == 0);
    if (WITH_AREA) {
        check_area();
    } else {
        CHECK(given == NULL);
    }
}

/* A refused area leaves SSH off, and the log gives the result of the File service. */
static void test_area_refused(void)
{
    service_result = CRUX_FILE_SERVICE_ERR_NO_RESOURCES;
    CHECK(crux_framework_ssh_port_start() == (WITH_AREA ? SSH_PORT_ERR_FILE_SERVICE : SSH_PORT_OK));
    CHECK(strcmp(calls, WITH_AREA ? "files " : "server ") == 0);
    if (WITH_AREA) {
        CHECK(logged_only(CRUX_LOG_ERROR, "ssh start refused at file service result=-10"));
    }
}

static void test_server_refused(void)
{
    server_result = CRUX_ERR_NO_DATA;
    CHECK(crux_framework_ssh_port_start() == SSH_PORT_ERR_HOST_KEY);
    CHECK(strcmp(calls, WITH_AREA ? "files list server " : "server ") == 0);
}

#else
/* Without SSH the area starts alone, and the caller reports the result. */
static void test_started(void)
{
    CHECK(crux_framework_file_area_port_start() == 0);
    CHECK(strcmp(calls, "files list ") == 0);
    CHECK(strcmp(logged, "") == 0);
    check_area();
}

static void test_area_refused(void)
{
    service_result = CRUX_FILE_SERVICE_ERR_NO_RESOURCES;
    CHECK(crux_framework_file_area_port_start() == (int)CRUX_FILE_SERVICE_ERR_NO_RESOURCES);
    CHECK(strcmp(calls, "files ") == 0);
}
#endif

#ifdef CONFIG_CRUX_FRAMEWORK_FILE_AREA
/* The start of the image, with SSH or without: neither result shows the state of the directory. */
static void start_the_area(void)
{
#if defined(CONFIG_CRUX_FRAMEWORK_SSH) && !defined(CONFIG_CRUX_FRAMEWORK_UPDATE)
    CHECK(crux_framework_ssh_port_start() == SSH_PORT_OK);
#else
    CHECK(crux_framework_file_area_port_start() == 0);
#endif
    CHECK(listings_open == 0);
}

/* The File service marks the area failed and says so to nobody, so the log has one line. */
static void check_not_listed(int result)
{
    char line[160];
    const char *found;

    start_the_area();
    (void)snprintf(line, sizeof line,
                   "%d mgmt file area not listed result=%d: it may not work until a restart\n",
                   (int)CRUX_LOG_ERROR, result);
    found = strstr(logged, line);
    CHECK(found == logged);
    CHECK(found == NULL || strstr(&found[strlen(line)], "file area") == NULL);
}

static void test_area_not_opened(void)
{
    open_result = CRUX_FILE_ERR_IO;
    check_not_listed((int)CRUX_FILE_ERR_IO);
}

static void test_area_not_read(void)
{
    end_result = CRUX_FILE_ERR_IO;
    check_not_listed((int)CRUX_FILE_ERR_IO);
}

/* The listing gives its handle back, but the close reports an error. */
static void test_area_not_closed(void)
{
    close_result = CRUX_FILE_ERR_IO;
    check_not_listed((int)CRUX_FILE_ERR_IO);
}

/* Two errors, one line: the first says more about the cause. */
static void test_area_not_read_or_closed(void)
{
    end_result = CRUX_FILE_ERR_INVALID_STATE;
    close_result = CRUX_FILE_ERR_IO;
    check_not_listed((int)CRUX_FILE_ERR_INVALID_STATE);
}

static void test_area_full(void)
{
    entries_left = MOST_ENTRIES;
    start_the_area();
    CHECK(reads == MOST_ENTRIES + 1u);
    CHECK(strstr(logged, "file area") == NULL);
}

/* A listing that goes on past every possible entry must not hold up the start. */
static void test_area_without_an_end(void)
{
    entries_left = 10u * MOST_ENTRIES;
    check_not_listed((int)CRUX_FILE_PARTIAL);
    CHECK(reads == MOST_ENTRIES + 1u);
}

/* The Access start has logged a root that it could not bind (access_start.c). */
static void test_area_not_bound(void)
{
    open_result = CRUX_FILE_ERR_NOT_READY;
    start_the_area();
    CHECK(strstr(logged, "file area") == NULL);
}
#endif

int main(int argc, char **argv)
{
    const char *scenario = argc > 1 ? argv[1] : "";

    if (strcmp(scenario, "started") == 0) {
        test_started();
    } else if (strcmp(scenario, "area_refused") == 0) {
        test_area_refused();
#ifdef CONFIG_CRUX_FRAMEWORK_FILE_AREA
    } else if (strcmp(scenario, "area_not_opened") == 0) {
        test_area_not_opened();
    } else if (strcmp(scenario, "area_not_read") == 0) {
        test_area_not_read();
    } else if (strcmp(scenario, "area_not_closed") == 0) {
        test_area_not_closed();
    } else if (strcmp(scenario, "area_not_read_or_closed") == 0) {
        test_area_not_read_or_closed();
    } else if (strcmp(scenario, "area_full") == 0) {
        test_area_full();
    } else if (strcmp(scenario, "area_without_an_end") == 0) {
        test_area_without_an_end();
    } else if (strcmp(scenario, "area_not_bound") == 0) {
        test_area_not_bound();
#endif
#ifdef CONFIG_CRUX_FRAMEWORK_SSH
    } else if (strcmp(scenario, "server_refused") == 0) {
        test_server_refused();
#endif
    } else {
        printf("unknown scenario \"%s\"\n", scenario);
        return 2;
    }
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
