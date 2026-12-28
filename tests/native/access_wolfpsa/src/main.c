/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Access, the credential store and the security events from the Zephyr module under
 * CONFIG_CRUX_ACCESS, on wolfPSA, a real FatFs on a file-backed disk and the Crux Logging provider.
 * run_access_wolfpsa.py runs this image twice on one disk, and the store's state at start selects
 * the suite: on a blank disk, the first account, logins, their security events and concurrent
 * callers; on the second run, what the first one stored. Test only: the entropy is test-only and
 * the first account is a declared input.
 */
#include <crux/access.h>
#include <crux/credential_store.h>
#include <crux/file_zephyr.h>
#include <crux/security_event.h>
#include <crux/time.h>
#include <crux_access_adapter.h>
#include <crux_credential_adapter.h>

#include <ff.h>
#include <string.h>
#include <zephyr/fs/fs.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>
#include <zephyr/ztest.h>

enum { ROOT_SLOT_A = 1, ROOT_SLOT_B = 2 };
#define MOUNT_POINT "/SD:"
#define DISK_NAME "SD:"
#define PATH_SLOT_A MOUNT_POINT "/secure-a"
#define PATH_SLOT_B MOUNT_POINT "/secure-b"
#define ADMIN "admin"
#define ADMIN_PASSWORD "wolf access test password"
#define WRONG_PASSWORD "this is the wrong password"
#define VIEWER_PASSWORD "a viewer's own password"
#define PERMISSION_READ "wolf.test.read"
#define WORKERS 4
#define CREATED 2
#define ATTEMPTS 40

static const char *const admin_permissions[] = {
    CRUX_ACCESS_PERMISSION_MANAGE, CRUX_SECURITY_EVENT_PERMISSION_READ, PERMISSION_READ};
static const char *const viewer_permissions[] = {PERMISSION_READ};
static const crux_access_role_t roles[] = {
    {"administrator", admin_permissions, ARRAY_SIZE(admin_permissions)},
    {"viewer", viewer_permissions, ARRAY_SIZE(viewer_permissions)},
};
static const crux_access_policy_t policy = {roles, ARRAY_SIZE(roles), 15u * 60u, 8u * 3600u, NULL};
static const char *const created_names[CREATED] = {"viewer1", "viewer2"};

static FATFS fat;
static struct fs_mount_t mount = {
    .type = FS_FATFS,
    .mnt_point = MOUNT_POINT,
    .fs_data = &fat,
    .flags = FS_MOUNT_FLAG_NO_FORMAT,
};
static crux_credential_state_t state_at_start = CRUX_CREDENTIAL_STATE_UNUSABLE;
static crux_access_session_t admin;

static bool directory_ready(const char *path)
{
    int result = fs_mkdir(path);
    return result == 0 || result == -EEXIST;
}

static bool medium_ready(void)
{
    if (fs_mount(&mount) != 0) {
        if (fs_mkfs(FS_FATFS, (uintptr_t)DISK_NAME, NULL, 0) != 0 || fs_mount(&mount) != 0) {
            return false;
        }
        printk("ACCESS WOLF formatted the disk\n");
    }
    return directory_ready(PATH_SLOT_A) && directory_ready(PATH_SLOT_B) &&
           crux_file_zephyr_bind_root(ROOT_SLOT_A, PATH_SLOT_A) == CRUX_FILE_OK &&
           crux_file_zephyr_bind_root(ROOT_SLOT_B, PATH_SLOT_B) == CRUX_FILE_OK;
}

static crux_access_origin_t web_origin(uint8_t host)
{
    crux_access_origin_t origin = {.channel = CRUX_ACCESS_CHANNEL_WEB, .source_length = 4};
    origin.source[0] = 192;
    origin.source[2] = 2;
    origin.source[3] = host;
    return origin;
}

/* A login that waits out the delay window and a verification running on the same slot, as a client
 * retries. It never retries a refusal. */
static crux_access_result_t login(const char *user, const char *password, uint8_t host,
                                  crux_access_session_t *session)
{
    crux_access_origin_t origin = web_origin(host);
    crux_access_result_t result = CRUX_ACCESS_ERR_BUSY;
    for (int attempt = 0; attempt < ATTEMPTS; ++attempt) {
        uint32_t retry_after_ms = 0;
        result = crux_access_login_password(user, password, strlen(password), &origin, session,
                                            &retry_after_ms);
        if (result != CRUX_ACCESS_ERR_BUSY && result != CRUX_ACCESS_ERR_RETRY_LATER) {
            break;
        }
        k_msleep((int32_t)MAX(retry_after_ms, 20u));
    }
    return result;
}

static bool first_boot(const void *state)
{
    ARG_UNUSED(state);
    return state_at_start == CRUX_CREDENTIAL_STATE_EMPTY;
}

static bool later_boot(const void *state)
{
    ARG_UNUSED(state);
    return state_at_start == CRUX_CREDENTIAL_STATE_VALID;
}

ZTEST(first_boot, test_01_first_account_and_logins)
{
    static const crux_access_origin_t serial = {.channel = CRUX_ACCESS_CHANNEL_SERIAL};
    crux_access_session_t refused = {0};

    zassert_equal(login(ADMIN, ADMIN_PASSWORD, 1, &refused), CRUX_ACCESS_ERR_DENIED,
                  "no account yet");
    zassert_equal(crux_access_provision_first_account(ADMIN, ADMIN_PASSWORD, strlen(ADMIN_PASSWORD),
                                                      "administrator", &serial),
                  CRUX_ACCESS_OK);
    zassert_equal(crux_credential_state(), CRUX_CREDENTIAL_STATE_VALID, "the account was stored");
    zassert_equal(login(ADMIN, WRONG_PASSWORD, 1, &refused), CRUX_ACCESS_ERR_DENIED);
    zassert_equal(refused.value, 0u);
    zassert_equal(login(ADMIN, ADMIN_PASSWORD, 1, &admin), CRUX_ACCESS_OK);
    zassert_equal(crux_access_check(admin, PERMISSION_READ), CRUX_ACCESS_OK);
    zassert_equal(crux_access_check(admin, "nothing.names.this"), CRUX_ACCESS_ERR_DENIED);
}

/* Finds the first retained record of this identifier and user. */
static bool find_event(crux_access_session_t session, crux_security_event_id_t id, const char *user,
                       crux_security_event_record_t *record)
{
    uint32_t cursor = 0;
    while (crux_security_event_read(session, &cursor, record) == CRUX_SECURITY_READ_OK) {
        if (record->id == id && strcmp(record->user, user) == 0) {
            return true;
        }
    }
    return false;
}

/* What test_01 did is in the event ring, and the drain thread hands every record to Logging. It
 * runs before the concurrent callers, whose events may push these out of the ring. */
ZTEST(first_boot, test_02_security_events)
{
    crux_security_event_record_t record;
    crux_security_event_stats_t stats = {0};

    zassert_true(find_event(admin, CRUX_SECURITY_EVENT_ID_ACCESS_PROVISIONED, ADMIN, &record));
    zassert_equal(record.result, CRUX_SECURITY_EVENT_OK);
    zassert_true(find_event(admin, CRUX_SECURITY_EVENT_ID_ACCESS_LOGIN_FAILED, "", &record),
                 "the login before the first account names no account");
    zassert_equal(record.result, CRUX_SECURITY_EVENT_DENIED);
    zassert_true(find_event(admin, CRUX_SECURITY_EVENT_ID_ACCESS_LOGIN_FAILED, ADMIN, &record));
    zassert_equal(record.result, CRUX_SECURITY_EVENT_DENIED);
    zassert_equal(record.channel, CRUX_ACCESS_CHANNEL_WEB);
    zassert_true(find_event(admin, CRUX_SECURITY_EVENT_ID_ACCESS_LOGIN_OK, ADMIN, &record));
    zassert_equal(record.result, CRUX_SECURITY_EVENT_OK);

    for (int wait = 0; wait < 50; ++wait) {
        zassert_equal(crux_security_event_get_stats(&stats), CRUX_OK);
        if (stats.delivered >= stats.emitted) {
            break;
        }
        k_msleep(100);
    }
    zassert_true(stats.emitted >= 4u, "emitted %u", stats.emitted);
    zassert_true(stats.delivered >= stats.emitted, "delivered %u of %u", stats.delivered,
                 stats.emitted);
    zassert_equal(stats.dropped, 0u);
    zassert_equal(stats.log_errors, 0u);
}

/* Threads that call Access at once: logins with the right and the wrong password from four sources,
 * beside an administrator who creates accounts, which seals the store with a fresh nonce each time.
 * Each derives, keys a hash, draws random bytes and seals through wolfPSA. A native_sim thread runs
 * until it blocks, so the callers change over only at their waits. The case shows that each caller
 * gets its own result. It does not show that two PSA calls ever overlapped, that wolfPSA's lock was
 * ever contended, or that there is no race. */
struct job {
    const char *user;
    const char *password;
    uint8_t host;
    crux_access_result_t result;
    crux_access_session_t session;
};

static struct job jobs[WORKERS] = {
    {.user = ADMIN, .password = ADMIN_PASSWORD, .host = 11},
    {.user = ADMIN, .password = WRONG_PASSWORD, .host = 12},
    {.user = ADMIN, .password = ADMIN_PASSWORD, .host = 13},
    {.user = ADMIN, .password = WRONG_PASSWORD, .host = 14},
};
static crux_access_result_t created[CREATED];
static K_THREAD_STACK_ARRAY_DEFINE(stacks, WORKERS + 1, 16384);
static struct k_thread threads[WORKERS + 1];

static void login_worker(void *job_pointer, void *unused1, void *unused2)
{
    ARG_UNUSED(unused1);
    ARG_UNUSED(unused2);
    struct job *job = job_pointer;
    job->result = login(job->user, job->password, job->host, &job->session);
}

static void create_worker(void *unused0, void *unused1, void *unused2)
{
    ARG_UNUSED(unused0);
    ARG_UNUSED(unused1);
    ARG_UNUSED(unused2);
    for (size_t index = 0; index < CREATED; ++index) {
        created[index] = crux_access_account_create(admin, created_names[index], "viewer",
                                                    VIEWER_PASSWORD, strlen(VIEWER_PASSWORD));
    }
}

ZTEST(first_boot, test_03_concurrent_callers)
{
    zassert_equal(crux_access_check(admin, PERMISSION_READ), CRUX_ACCESS_OK, "test_01 logged in");
    for (size_t index = 0; index < WORKERS; ++index) {
        k_thread_create(&threads[index], stacks[index], K_THREAD_STACK_SIZEOF(stacks[index]),
                        login_worker, &jobs[index], NULL, NULL, K_PRIO_PREEMPT(7), 0, K_NO_WAIT);
    }
    k_thread_create(&threads[WORKERS], stacks[WORKERS], K_THREAD_STACK_SIZEOF(stacks[WORKERS]),
                    create_worker, NULL, NULL, NULL, K_PRIO_PREEMPT(7), 0, K_NO_WAIT);
    for (size_t index = 0; index <= WORKERS; ++index) {
        zassert_equal(k_thread_join(&threads[index], K_SECONDS(600)), 0, "worker %zu", index);
    }

    for (size_t index = 0; index < WORKERS; ++index) {
        const struct job *job = &jobs[index];
        if (strcmp(job->password, ADMIN_PASSWORD) == 0) {
            zassert_equal(job->result, CRUX_ACCESS_OK, "right password, worker %zu: %d", index,
                          (int)job->result);
            zassert_equal(crux_access_check(job->session, PERMISSION_READ), CRUX_ACCESS_OK);
        } else {
            zassert_equal(job->result, CRUX_ACCESS_ERR_DENIED, "wrong password, worker %zu: %d",
                          index, (int)job->result);
            zassert_equal(job->session.value, 0u);
        }
    }
    for (size_t index = 0; index < CREATED; ++index) {
        zassert_equal(created[index], CRUX_ACCESS_OK, "account %zu: %d", index,
                      (int)created[index]);
    }
    crux_access_session_t viewer = {0};
    zassert_equal(login(created_names[0], VIEWER_PASSWORD, 21, &viewer), CRUX_ACCESS_OK);
    zassert_equal(crux_access_check(viewer, PERMISSION_READ), CRUX_ACCESS_OK);
    zassert_equal(crux_access_check(viewer, CRUX_ACCESS_PERMISSION_MANAGE), CRUX_ACCESS_ERR_DENIED);
    printk("ACCESS WOLF first boot complete\n");
}

ZTEST_SUITE(first_boot, first_boot, NULL, NULL, NULL, NULL);

/* What the first run stored comes back through wolfPSA, from a file on the host. */
ZTEST(later_boot, test_01_stored_accounts_open)
{
    static const crux_access_origin_t serial = {.channel = CRUX_ACCESS_CHANNEL_SERIAL};
    crux_access_session_t session = {0};

    zassert_equal(crux_access_provision_first_account(ADMIN, ADMIN_PASSWORD, strlen(ADMIN_PASSWORD),
                                                      "administrator", &serial),
                  CRUX_ACCESS_ERR_DENIED, "provisioning stays closed");
    zassert_equal(login(ADMIN, WRONG_PASSWORD, 31, &session), CRUX_ACCESS_ERR_DENIED);
    zassert_equal(login(ADMIN, ADMIN_PASSWORD, 31, &session), CRUX_ACCESS_OK);
    for (size_t index = 0; index < CREATED; ++index) {
        crux_access_session_t viewer = {0};
        zassert_equal(login(created_names[index], VIEWER_PASSWORD, 32, &viewer), CRUX_ACCESS_OK,
                      "account %zu", index);
    }
    /* A change on this run: the store is saved, the old password stops working and the new one
     * logs in. The login uses the accounts in memory, so this does not show that the save of this
     * run can be read back from the disk. */
    zassert_equal(crux_access_account_reset_password(session, created_names[1], ADMIN_PASSWORD,
                                                     strlen(ADMIN_PASSWORD)),
                  CRUX_ACCESS_OK);
    crux_access_session_t reset = {0};
    bool must_change = false;
    zassert_equal(login(created_names[1], VIEWER_PASSWORD, 33, &reset), CRUX_ACCESS_ERR_DENIED,
                  "the old password");
    zassert_equal(login(created_names[1], ADMIN_PASSWORD, 33, &reset), CRUX_ACCESS_OK,
                  "the new password");
    zassert_equal(crux_access_session_must_change_password(reset, &must_change), CRUX_ACCESS_OK);
    zassert_true(must_change, "a reset password must be changed");
    printk("ACCESS WOLF later boot complete\n");
}

ZTEST_SUITE(later_boot, later_boot, NULL, NULL, NULL, NULL);

void test_main(void)
{
    bool started = crux_security_event_init(NULL, 0) == CRUX_OK &&
                   crux_realtime_init() == CRUX_OK && medium_ready();
    crux_credential_result_t store =
        started ? crux_credential_start(ROOT_SLOT_A, ROOT_SLOT_B) : CRUX_CREDENTIAL_ERR_UNUSABLE;
    started = started && store == CRUX_CREDENTIAL_OK;
    state_at_start = crux_credential_state();
    started = started && crux_access_init(&policy) == CRUX_ACCESS_OK &&
              crux_security_event_start() == CRUX_OK;
    printk("ACCESS WOLF started=%d store_at_start=%d thread_safe=%d\n", (int)started,
           (int)state_at_start, IS_ENABLED(CONFIG_WOLFPSA_THREAD_SAFE));
    if (!started) {
        ztest_test_fail();
    }
    ztest_run_all(NULL, false, 1, 1);
}
