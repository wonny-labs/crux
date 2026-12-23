/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The start and stop of the SSH server (crux_ssh_server.c) on the fake provider, with doubles for
 * Access, the host key store, the fingerprint and the command line. It shows the results that
 * <crux/ssh_zephyr.h> documents, and that the loaded host key is wiped once the provider has
 * started. The SSH protocol itself is for the provider suites.
 */
#include "crux_ssh_server.h"
#include "fake_provider.h"
#include "ssh_check.h"

#include <string.h>

#define KEY_LENGTH 64u
#define KEY_BYTE 0xa5u
#define USER "operator"

static const char fingerprint_text[] = "SHA256:0123456789abcdefghijklmnopqrstuvwxyzABCDEFG";

static struct {
    bool access_ready;
    crux_status_t load_result;
    unsigned loads;
    unsigned fingerprints;
    crux_status_t fingerprint_result;
    unsigned cli_providers;
    crux_status_t cli_result;
    crux_status_t start_result; /* What the recording provider returns instead of the fake's. */
    unsigned starts;
    uint8_t key_seen[CRUX_SSH_HOST_KEY_BYTES_MAX];
    size_t key_seen_length;
    unsigned closed;
    crux_status_t stop_in_callback;
    bool stop_from_callback;
    /* A start, a stop and a fingerprint read made while another call runs, and their results. */
    const crux_ssh_server_t *overlap_server;
    bool overlap_in_start;
    bool overlap_in_close;
    unsigned overlaps;
    crux_status_t overlap_results[3];
} doubles;

static char attachment_storage;

/* Calls start, stop and the fingerprint read from inside a provider call, while the outer call
 * holds the server. Each must return CRUX_ERR_BUSY and change nothing. */
static void overlap(void)
{
    char text[CRUX_SSH_SERVER_FINGERPRINT_SIZE];

    ++doubles.overlaps;
    doubles.overlap_results[0] = crux_ssh_server_start(doubles.overlap_server);
    doubles.overlap_results[1] = crux_ssh_server_stop();
    doubles.overlap_results[2] = crux_ssh_server_fingerprint(text, sizeof(text));
}

static bool every_overlap_was_busy(void)
{
    return doubles.overlaps == 1u && doubles.overlap_results[0] == CRUX_ERR_BUSY &&
           doubles.overlap_results[1] == CRUX_ERR_BUSY &&
           doubles.overlap_results[2] == CRUX_ERR_BUSY;
}

static bool access_ready(void)
{
    return doubles.access_ready;
}

static crux_status_t host_key_load(crux_ssh_key_type_t type, crux_ssh_host_key_t *host_key)
{
    ++doubles.loads;
    memset(host_key, 0, sizeof(*host_key));
    if (doubles.load_result != CRUX_OK) {
        return doubles.load_result;
    }
    host_key->type = type;
    memset(host_key->key, KEY_BYTE, KEY_LENGTH);
    host_key->length = KEY_LENGTH;
    return CRUX_OK;
}

static crux_status_t fingerprint(crux_ssh_key_type_t type, const uint8_t *host_key,
                                 size_t host_key_length, char *text, size_t size)
{
    (void)type;
    ++doubles.fingerprints;
    if (doubles.fingerprint_result != CRUX_OK) {
        return doubles.fingerprint_result;
    }
    if (host_key == NULL || host_key_length != KEY_LENGTH || host_key[0] != KEY_BYTE ||
        size < sizeof(fingerprint_text)) {
        return CRUX_ERR_INVALID_ARGUMENT;
    }
    memcpy(text, fingerprint_text, sizeof(fingerprint_text));
    return CRUX_OK;
}

static crux_status_t cli_set_provider(const crux_ssh_provider_t *provider)
{
    ++doubles.cli_providers;
    return provider == NULL ? CRUX_ERR_INVALID_ARGUMENT : doubles.cli_result;
}

/* The fake provider, with a start that records the host key it was given, while it is given. */
static crux_ssh_provider_t recording;

static crux_status_t recording_start(const crux_ssh_config_t *config,
                                     const crux_ssh_callbacks_t *callbacks)
{
    ++doubles.starts;
    doubles.key_seen_length = 0;
    if (config != NULL && config->host_key != NULL &&
        config->host_key_length <= sizeof(doubles.key_seen)) {
        memcpy(doubles.key_seen, config->host_key, config->host_key_length);
        doubles.key_seen_length = config->host_key_length;
    }
    if (doubles.overlap_in_start) {
        overlap();
    }
    if (doubles.start_result != CRUX_OK) {
        return doubles.start_result;
    }
    return crux_ssh_fake_provider()->start(config, callbacks);
}

/* ---- Callbacks: a password login that the test accepts, and a count of closed connections. ----
 */

static crux_ssh_auth_result_t password(void *context, const crux_ssh_peer_t *peer, const char *user,
                                       const uint8_t *secret, size_t length,
                                       crux_ssh_attachment_t **attachment)
{
    (void)context;
    (void)peer;
    (void)secret;
    (void)length;
    if (doubles.stop_from_callback) {
        doubles.stop_in_callback = crux_ssh_server_stop();
    }
    if (strcmp(user, USER) != 0) {
        return CRUX_SSH_AUTH_DENIED;
    }
    *attachment = (crux_ssh_attachment_t *)&attachment_storage;
    return CRUX_SSH_AUTH_ACCEPTED;
}

static crux_ssh_auth_result_t key_check(void *context, const crux_ssh_peer_t *peer,
                                        const char *user, crux_ssh_key_type_t key_type,
                                        const uint8_t *key, size_t key_length, bool signed_request)
{
    (void)context;
    (void)peer;
    (void)user;
    (void)key_type;
    (void)key;
    (void)key_length;
    (void)signed_request;
    return CRUX_SSH_AUTH_DENIED;
}

static crux_ssh_auth_result_t key_verified(void *context, const crux_ssh_peer_t *peer,
                                           const char *user, crux_ssh_key_type_t key_type,
                                           const uint8_t *key, size_t key_length,
                                           crux_ssh_attachment_t **attachment)
{
    (void)context;
    (void)peer;
    (void)user;
    (void)key_type;
    (void)key;
    (void)key_length;
    (void)attachment;
    return CRUX_SSH_AUTH_DENIED;
}

static void key_failed(void *context, const crux_ssh_peer_t *peer, const char *user)
{
    (void)context;
    (void)peer;
    (void)user;
}

static int shell(void *context, crux_ssh_attachment_t *attachment, crux_ssh_channel_t *channel,
                 bool terminal)
{
    (void)context;
    (void)attachment;
    (void)channel;
    (void)terminal;
    return 0;
}

static int exec(void *context, crux_ssh_attachment_t *attachment, crux_ssh_channel_t *channel,
                const char *command, size_t command_length)
{
    (void)context;
    (void)attachment;
    (void)channel;
    (void)command;
    (void)command_length;
    return 0;
}

static crux_status_t sftp_open(void *context, crux_ssh_attachment_t *attachment,
                               crux_ssh_file_handle_t **handle)
{
    (void)context;
    (void)attachment;
    (void)handle;
    return CRUX_ERR_NOT_SUPPORTED;
}

static void sftp_close(void *context, crux_ssh_attachment_t *attachment,
                       crux_ssh_file_handle_t *handle)
{
    (void)context;
    (void)attachment;
    (void)handle;
}

static bool session_alive(void *context, crux_ssh_attachment_t *attachment)
{
    (void)context;
    return attachment != NULL;
}

static void connection_closed(void *context, crux_ssh_attachment_t *attachment)
{
    (void)context;
    (void)attachment;
    ++doubles.closed;
    if (doubles.overlap_in_close && doubles.closed == 1u) {
        overlap();
    }
}

static const crux_ssh_callbacks_t callbacks = {
    .password = password,
    .key_check = key_check,
    .key_verified = key_verified,
    .key_failed = key_failed,
    .shell = shell,
    .exec = exec,
    .sftp_open = sftp_open,
    .sftp_close = sftp_close,
    .session_alive = session_alive,
    .connection_closed = connection_closed,
};

/* ---- Set-up ---- */

static crux_ssh_server_t description(void)
{
    crux_ssh_server_t server = {
        .provider = &recording,
        .callbacks = &callbacks,
        .config = {.port = 22u,
                   .max_connections = 2u,
                   .max_auth_attempts = 3u,
                   .auth_timeout_ms = 30000u,
                   .io_timeout_ms = 200u},
        .host_key_type = CRUX_SSH_KEY_ED25519,
        .access_ready = access_ready,
        .host_key_load = host_key_load,
        .fingerprint = fingerprint,
        .cli_set_provider = cli_set_provider,
    };

    return server;
}

/* Stops a server that a case left running, and resets every double. */
static void reset(void)
{
    doubles.overlap_in_start = false;
    doubles.overlap_in_close = false;
    (void)crux_ssh_server_stop();
    crux_ssh_fake_reset();
    memset(&doubles, 0, sizeof(doubles));
    doubles.access_ready = true;
    doubles.load_result = CRUX_OK;
    doubles.cli_result = CRUX_OK;
    doubles.start_result = CRUX_OK;
    doubles.fingerprint_result = CRUX_OK;
    recording = *crux_ssh_fake_provider();
    recording.start = recording_start;
}

static bool held_key_is_wiped(void)
{
    const crux_ssh_host_key_t *held = crux_ssh_server_test_held_key();
    const uint8_t *bytes = (const uint8_t *)held;

    for (size_t i = 0; i < sizeof(*held); ++i) {
        if (bytes[i] != 0u) {
            return false;
        }
    }
    return true;
}

static bool client_logs_in(int *connection)
{
    const crux_ssh_test_client_t *client = crux_ssh_fake_client();

    return client->connect(&client->peer_a, connection) &&
           client->password(*connection, USER, strlen(USER), "secret");
}

/* ---- Cases ---- */

static void test_start_serves_and_stop_ends_it(void)
{
    const crux_ssh_server_t server = description();
    char text[CRUX_SSH_SERVER_FINGERPRINT_SIZE];
    int connection = -1;

    reset();
    SSH_CHECK(crux_ssh_server_start(&server) == CRUX_OK);
    SSH_CHECK(doubles.loads == 1u && doubles.starts == 1u && doubles.cli_providers == 1u);
    SSH_CHECK(client_logs_in(&connection));
    SSH_CHECK(crux_ssh_server_fingerprint(text, sizeof(text)) == CRUX_OK);
    SSH_CHECK(strcmp(text, fingerprint_text) == 0);
    SSH_CHECK(crux_ssh_server_stop() == CRUX_OK);
    SSH_CHECK(crux_ssh_server_fingerprint(text, sizeof(text)) == CRUX_ERR_INVALID_STATE);
}

static void test_start_before_access_is_ready_loads_and_starts_nothing(void)
{
    const crux_ssh_server_t server = description();
    int connection = -1;

    reset();
    doubles.access_ready = false;
    SSH_CHECK(crux_ssh_server_start(&server) == CRUX_ERR_NOT_READY);
    SSH_CHECK(doubles.loads == 0u && doubles.starts == 0u && doubles.cli_providers == 0u);
    SSH_CHECK(!crux_ssh_fake_client()->connect(&crux_ssh_fake_client()->peer_a, &connection));
    SSH_CHECK(crux_ssh_server_stop() == CRUX_ERR_INVALID_STATE);
    /* Once Access is ready, the same call starts. */
    doubles.access_ready = true;
    SSH_CHECK(crux_ssh_server_start(&server) == CRUX_OK);
}

static void test_no_host_key_starts_nothing_and_makes_no_other_key(void)
{
    const crux_ssh_server_t server = description();
    char text[CRUX_SSH_SERVER_FINGERPRINT_SIZE];

    reset();
    doubles.load_result = CRUX_ERR_NOT_READY;
    SSH_CHECK(crux_ssh_server_start(&server) == CRUX_ERR_NO_DATA);
    SSH_CHECK(doubles.loads == 1u);
    SSH_CHECK(doubles.starts == 0u && doubles.cli_providers == 0u && doubles.fingerprints == 0u);
    SSH_CHECK(held_key_is_wiped());
    SSH_CHECK(crux_ssh_server_fingerprint(text, sizeof(text)) == CRUX_ERR_INVALID_STATE);
    SSH_CHECK(crux_ssh_server_stop() == CRUX_ERR_INVALID_STATE);
}

static void test_second_start_changes_nothing(void)
{
    const crux_ssh_server_t server = description();
    int connection = -1;

    reset();
    SSH_CHECK(crux_ssh_server_start(&server) == CRUX_OK);
    SSH_CHECK(client_logs_in(&connection));
    SSH_CHECK(crux_ssh_server_start(&server) == CRUX_ERR_INVALID_STATE);
    /* The store was not read again, the provider was not restarted, and the session stays. */
    SSH_CHECK(doubles.loads == 1u && doubles.starts == 1u);
    SSH_CHECK(crux_ssh_fake_client()->is_connected(connection));
    SSH_CHECK(doubles.closed == 0u);
}

static void test_stop_with_open_sessions_ends_each_before_it_returns(void)
{
    const crux_ssh_server_t server = description();
    int first = -1;
    int second = -1;

    reset();
    SSH_CHECK(crux_ssh_server_start(&server) == CRUX_OK);
    SSH_CHECK(client_logs_in(&first));
    SSH_CHECK(client_logs_in(&second));
    SSH_CHECK(crux_ssh_server_stop() == CRUX_OK);
    SSH_CHECK(doubles.closed == 2u);
    SSH_CHECK(!crux_ssh_fake_client()->is_connected(first));
    SSH_CHECK(!crux_ssh_fake_client()->is_connected(second));
    SSH_CHECK(crux_ssh_server_stop() == CRUX_ERR_INVALID_STATE);
}

static void test_stop_from_a_session_is_refused_and_the_server_keeps_running(void)
{
    const crux_ssh_server_t server = description();
    int connection = -1;

    reset();
    SSH_CHECK(crux_ssh_server_start(&server) == CRUX_OK);
    doubles.stop_from_callback = true;
    SSH_CHECK(client_logs_in(&connection));
    SSH_CHECK(doubles.stop_in_callback == CRUX_ERR_INVALID_STATE);
    doubles.stop_from_callback = false;
    SSH_CHECK(crux_ssh_fake_client()->is_connected(connection));
    SSH_CHECK(crux_ssh_server_stop() == CRUX_OK);
}

static void test_start_after_stop_loads_the_key_again(void)
{
    const crux_ssh_server_t server = description();
    char text[CRUX_SSH_SERVER_FINGERPRINT_SIZE];
    int connection = -1;

    reset();
    SSH_CHECK(crux_ssh_server_start(&server) == CRUX_OK);
    SSH_CHECK(crux_ssh_server_stop() == CRUX_OK);
    SSH_CHECK(crux_ssh_server_start(&server) == CRUX_OK);
    SSH_CHECK(doubles.loads == 2u && doubles.starts == 2u && doubles.cli_providers == 2u);
    SSH_CHECK(held_key_is_wiped());
    SSH_CHECK(client_logs_in(&connection));
    SSH_CHECK(crux_ssh_server_fingerprint(text, sizeof(text)) == CRUX_OK);
}

static void test_loaded_key_is_wiped_once_the_provider_holds_its_own(void)
{
    const crux_ssh_server_t server = description();
    int connection = -1;

    reset();
    SSH_CHECK(crux_ssh_server_start(&server) == CRUX_OK);
    /* The provider had the key during start() ... */
    SSH_CHECK(doubles.key_seen_length == KEY_LENGTH);
    SSH_CHECK(doubles.key_seen[0] == KEY_BYTE && doubles.key_seen[KEY_LENGTH - 1u] == KEY_BYTE);
    /* ... and the loaded copy is zero, its type and length too, while the server runs. */
    SSH_CHECK(held_key_is_wiped());
    SSH_CHECK(client_logs_in(&connection));
}

static void test_every_failure_after_the_load_wipes_the_key(void)
{
    crux_ssh_server_t server = description();

    reset();
    doubles.start_result = CRUX_ERR_IO;
    SSH_CHECK(crux_ssh_server_start(&server) == CRUX_ERR_IO);
    SSH_CHECK(doubles.key_seen_length == KEY_LENGTH);
    SSH_CHECK(held_key_is_wiped());
    SSH_CHECK(crux_ssh_server_stop() == CRUX_ERR_INVALID_STATE);

    reset();
    doubles.cli_result = CRUX_ERR_INVALID_ARGUMENT;
    SSH_CHECK(crux_ssh_server_start(&server) == CRUX_ERR_IO);
    SSH_CHECK(doubles.starts == 0u);
    SSH_CHECK(held_key_is_wiped());

    reset();
    doubles.fingerprint_result = CRUX_ERR_IO;
    SSH_CHECK(crux_ssh_server_start(&server) == CRUX_ERR_IO);
    SSH_CHECK(doubles.fingerprints == 1u && doubles.starts == 0u && doubles.cli_providers == 0u);
    SSH_CHECK(held_key_is_wiped());
}

static void test_a_missing_dependency_is_refused_before_anything_runs(void)
{
    crux_ssh_server_t server = description();

    reset();
    SSH_CHECK(crux_ssh_server_start(NULL) == CRUX_ERR_INVALID_ARGUMENT);
    server.fingerprint = NULL;
    SSH_CHECK(crux_ssh_server_start(&server) == CRUX_ERR_INVALID_ARGUMENT);
    server = description();
    server.access_ready = NULL;
    SSH_CHECK(crux_ssh_server_start(&server) == CRUX_ERR_INVALID_ARGUMENT);
    server = description();
    server.host_key_load = NULL;
    SSH_CHECK(crux_ssh_server_start(&server) == CRUX_ERR_INVALID_ARGUMENT);
    server = description();
    server.callbacks = NULL;
    SSH_CHECK(crux_ssh_server_start(&server) == CRUX_ERR_INVALID_ARGUMENT);
    server = description();
    server.provider = NULL;
    SSH_CHECK(crux_ssh_server_start(&server) == CRUX_ERR_INVALID_ARGUMENT);
    SSH_CHECK(doubles.loads == 0u && doubles.starts == 0u);
    /* Nothing was left half started. */
    SSH_CHECK(crux_ssh_server_start(&(crux_ssh_server_t){0}) == CRUX_ERR_INVALID_ARGUMENT);
    server = description();
    SSH_CHECK(crux_ssh_server_start(&server) == CRUX_OK);
}

static void test_no_command_line_is_allowed(void)
{
    crux_ssh_server_t server = description();

    reset();
    server.cli_set_provider = NULL;
    SSH_CHECK(crux_ssh_server_start(&server) == CRUX_OK);
    SSH_CHECK(doubles.cli_providers == 0u);
}

static void test_calls_during_a_start_are_busy_and_change_nothing(void)
{
    const crux_ssh_server_t server = description();
    char text[CRUX_SSH_SERVER_FINGERPRINT_SIZE];
    int connection = -1;

    reset();
    doubles.overlap_server = &server;
    doubles.overlap_in_start = true;
    SSH_CHECK(crux_ssh_server_start(&server) == CRUX_OK);
    SSH_CHECK(every_overlap_was_busy());
    /* The overlapping start loaded no key and started no provider. */
    SSH_CHECK(doubles.loads == 1u && doubles.starts == 1u && doubles.cli_providers == 1u);
    SSH_CHECK(held_key_is_wiped());
    SSH_CHECK(client_logs_in(&connection));
    SSH_CHECK(crux_ssh_server_fingerprint(text, sizeof(text)) == CRUX_OK);
    SSH_CHECK(strcmp(text, fingerprint_text) == 0);
    SSH_CHECK(crux_ssh_server_stop() == CRUX_OK);
}

static void test_calls_during_a_failed_start_are_busy_and_leave_it_stopped(void)
{
    const crux_ssh_server_t server = description();
    char text[CRUX_SSH_SERVER_FINGERPRINT_SIZE];

    reset();
    doubles.overlap_server = &server;
    doubles.overlap_in_start = true;
    doubles.start_result = CRUX_ERR_IO;
    SSH_CHECK(crux_ssh_server_start(&server) == CRUX_ERR_IO);
    SSH_CHECK(every_overlap_was_busy());
    SSH_CHECK(doubles.loads == 1u && doubles.starts == 1u);
    SSH_CHECK(held_key_is_wiped());
    SSH_CHECK(crux_ssh_server_fingerprint(text, sizeof(text)) == CRUX_ERR_INVALID_STATE);
    SSH_CHECK(crux_ssh_server_stop() == CRUX_ERR_INVALID_STATE);
}

static void test_calls_during_a_stop_are_busy_and_the_stop_completes(void)
{
    const crux_ssh_server_t server = description();
    char text[CRUX_SSH_SERVER_FINGERPRINT_SIZE];
    int first = -1;
    int second = -1;

    reset();
    doubles.overlap_server = &server;
    SSH_CHECK(crux_ssh_server_start(&server) == CRUX_OK);
    SSH_CHECK(client_logs_in(&first));
    SSH_CHECK(client_logs_in(&second));
    doubles.overlap_in_close = true;
    SSH_CHECK(crux_ssh_server_stop() == CRUX_OK);
    SSH_CHECK(every_overlap_was_busy());
    /* The overlapping start neither loaded a key nor started the provider again. */
    SSH_CHECK(doubles.loads == 1u && doubles.starts == 1u);
    SSH_CHECK(doubles.closed == 2u);
    SSH_CHECK(!crux_ssh_fake_client()->is_connected(first));
    SSH_CHECK(!crux_ssh_fake_client()->is_connected(second));
    SSH_CHECK(crux_ssh_server_fingerprint(text, sizeof(text)) == CRUX_ERR_INVALID_STATE);
    SSH_CHECK(crux_ssh_server_stop() == CRUX_ERR_INVALID_STATE);
}

static void test_fingerprint_arguments(void)
{
    const crux_ssh_server_t server = description();
    char text[CRUX_SSH_SERVER_FINGERPRINT_SIZE];

    reset();
    SSH_CHECK(crux_ssh_server_fingerprint(text, sizeof(text)) == CRUX_ERR_INVALID_STATE);
    SSH_CHECK(crux_ssh_server_start(&server) == CRUX_OK);
    SSH_CHECK(crux_ssh_server_fingerprint(NULL, sizeof(text)) == CRUX_ERR_INVALID_ARGUMENT);
    SSH_CHECK(crux_ssh_server_fingerprint(text, sizeof(text) - 1u) == CRUX_ERR_INVALID_ARGUMENT);
}

int main(void)
{
    test_start_serves_and_stop_ends_it();
    test_start_before_access_is_ready_loads_and_starts_nothing();
    test_no_host_key_starts_nothing_and_makes_no_other_key();
    test_second_start_changes_nothing();
    test_stop_with_open_sessions_ends_each_before_it_returns();
    test_stop_from_a_session_is_refused_and_the_server_keeps_running();
    test_start_after_stop_loads_the_key_again();
    test_loaded_key_is_wiped_once_the_provider_holds_its_own();
    test_every_failure_after_the_load_wipes_the_key();
    test_a_missing_dependency_is_refused_before_anything_runs();
    test_no_command_line_is_allowed();
    test_calls_during_a_start_are_busy_and_change_nothing();
    test_calls_during_a_failed_start_are_busy_and_leave_it_stopped();
    test_calls_during_a_stop_are_busy_and_the_stop_completes();
    test_fingerprint_arguments();
    reset();
    printf("%u failures\n", ssh_check_failures);
    return ssh_check_failures == 0 ? 0 : 1;
}
