/* SPDX-License-Identifier: Apache-2.0 */

/* The start of the file area, against fakes of the Crux File service, the Crux SSH server and
 * Logging. CMakeLists.txt builds one program per image: "alone" has no SSH and starts the area
 * itself (framework/compose/file_area_start.c), "ssh_sftp" starts it through the SSH step
 * (framework/compose/ssh_start.c), "ssh" has no SFTP and so no area, and "ssh_sftp_update" has the
 * update commands, whose image starts the area in a step before the SSH step. The start runs once
 * per program, so the first argument picks the scenario of a run. */

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "file_area_port.h"
#include "storage_port.h"
#ifdef CONFIG_CRUX_FRAMEWORK_SSH
#include "ssh_port.h"
#endif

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

/* The one area: its name, root, permissions, limits and modes, and the roots it may not use. */
static void check_area(void)
{
    CHECK(given != NULL);
    if (given == NULL) {
        return;
    }
    CHECK(given->area_count == 1u);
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
    CHECK(strcmp(calls, WITH_AREA ? "files server " : "server ") == 0);
    CHECK(logged_only(CRUX_LOG_INFO, "ssh started on port 22 host key SHA256:test"));
    CHECK(crux_framework_ssh_port_start() == SSH_PORT_ERR_ALREADY_STARTED);
    CHECK(strcmp(calls, WITH_AREA ? "files server " : "server ") == 0);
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
    CHECK(strcmp(calls, WITH_AREA ? "files server " : "server ") == 0);
}

#else
/* Without SSH the area starts alone, and the caller reports the result. */
static void test_started(void)
{
    CHECK(crux_framework_file_area_port_start() == 0);
    CHECK(strcmp(calls, "files ") == 0);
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

int main(int argc, char **argv)
{
    const char *scenario = argc > 1 ? argv[1] : "";

    if (strcmp(scenario, "started") == 0) {
        test_started();
    } else if (strcmp(scenario, "area_refused") == 0) {
        test_area_refused();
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
