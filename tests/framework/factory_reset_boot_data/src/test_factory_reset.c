/* SPDX-License-Identifier: Apache-2.0 */

/* A factory reset leaves the boot data of the device alone, and what it erases on the volume.
 *
 * The image starts the framework on a prepared volume beside two image slots, the stored minimum
 * and the attempt record. The test stores one of each kind of user data, asks for the factory reset
 * as the serial command does, and lets the framework's reboot thread carry it out. Where the device
 * would reset, the power of the eMMC model goes off, so that only what is on the medium counts.
 *
 * README.md has the resulting table. What this scenario cannot show: the command line, SSH, the
 * update agent and MCUboot in the same image, a power cut during the factory reset, what a real
 * eMMC does, or anything on a board. */

#include "volume_disk.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <credential_internal.h>
#include <crux/access.h>
#include <crux/app.h>
#include <crux/log_file.h>
#include <crux/logging.h>
#include <crux/system.h>
#include <crux_access_adapter.h>
#include <crux_credential_adapter.h>
#include <emmc_sim.h>
#include <factory_reset.h>
#include <reboot_port.h>
#include <update_agent_port.h>
#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <zephyr/ztest.h>

#define VOLUME DT_PROP(DT_NODELABEL(crux_framework_storage), mount_point)
#define VOLUME_PARTITION DT_NODELABEL(volume_partition)
#define SECTOR 512u
#define DISK_SECTORS CONFIG_CRUX_EMMC_SIM_SECTORS
#define VOLUME_FIRST (DT_REG_ADDR(VOLUME_PARTITION) / SECTOR)
#define VOLUME_SECTORS (DT_REG_SIZE(VOLUME_PARTITION) / SECTOR)

#define USER "operator"
#define PASSWORD "quokka vexillum zymurgy"
#define STORED_MINIMUM 41u
/* Marks in the user data that are stored as they are, so that a search finds them. */
#define SETTING_MARK "setting-mark-7f3a"
#define APP_MARK "application-mark-91c2"
#define UPLOAD_MARK "upload-mark-5d0e"
#define LOG_MARK "log-mark-c46b"
#define CRASH_MARK "crash-mark-2a98"
#define OLD_MARK "old-directory-mark-b3f4"
#define OTHER_MARK "other-mark-e817"
/* Crux Reboot waits up to 15 s before a restart. */
#define RESET_WAIT K_SECONDS(120)
#define PATHS_MAX 24u

static const crux_access_origin_t origin = {CRUX_ACCESS_CHANNEL_SERIAL, {0}, 0u};
static const crux_image_attempt_t attempt = {
    .slot = 1u,
    .version = {.major = 3, .minor = 2, .revision = 1, .build = 9},
    .requested = true,
};
/* An SSH public key blob of type ssh-ed25519: the type and 32 bytes, each after its length. */
static const uint8_t ssh_user_key[51] = {0,   0,   0,   11,  's', 's', 'h', '-', 'e',
                                         'd', '2', '5', '5', '1', '9', 0,   0,   0,
                                         32,  1,   2,   3,   4,   5,   6,   7,   8};

static uint8_t disk_before[DISK_SECTORS * SECTOR];
static uint8_t disk_after[DISK_SECTORS * SECTOR];
static uint8_t slot_file[CRUX_CREDENTIAL_SLOT_BYTES];
static uint8_t slot_plain[CRUX_CREDENTIAL_SLOT_BYTES];
/* The start of the sealed records that hold the account. */
static uint8_t sealed_account[32];
static char paths[PATHS_MAX][64];
static size_t path_count;

static K_SEM_DEFINE(device_reset, 0, 1);

/* The framework's reboot thread is here when all of its work is done. */
crux_status_t __wrap_crux_system_reset(void);

crux_status_t __wrap_crux_system_reset(void)
{
    emmc_sim_cut_power_at(1u);
    k_sem_give(&device_reset);
    k_sleep(K_FOREVER);
    return CRUX_ERR_IO;
}

static void write_file(const char *directory, const char *name, const char *text)
{
    struct fs_file_t file;
    struct fs_dirent entry;
    char path[64];

    (void)snprintf(path, sizeof path, VOLUME "/%s", directory);
    if (fs_stat(path, &entry) != 0) {
        zassert_ok(fs_mkdir(path), "%s", path);
    }
    (void)snprintf(path, sizeof path, VOLUME "/%s/%s", directory, name);
    fs_file_t_init(&file);
    zassert_ok(fs_open(&file, path, FS_O_CREATE | FS_O_WRITE), "%s", path);
    zassert_equal(fs_write(&file, text, strlen(text)), (ssize_t)strlen(text), "%s", path);
    zassert_ok(fs_close(&file), "%s", path);
}

/* Every file on the volume, by its path below the mount point. */
static void list_files(const char *directory)
{
    struct fs_dir_t dir;
    struct fs_dirent entry;

    fs_dir_t_init(&dir);
    zassert_ok(fs_opendir(&dir, directory), "%s", directory);
    for (;;) {
        char path[64];

        zassert_ok(fs_readdir(&dir, &entry), "%s", directory);
        if (entry.name[0] == '\0') {
            break;
        }
        zassert_true(snprintf(path, sizeof path, "%s/%s", directory, entry.name) <
                     (int)sizeof path);
        if (entry.type == FS_DIR_ENTRY_DIR) {
            list_files(path);
        } else {
            zassert_true(path_count < PATHS_MAX);
            strcpy(paths[path_count++], path + sizeof VOLUME);
        }
    }
    zassert_ok(fs_closedir(&dir));
}

static size_t files_below(const char *directory)
{
    size_t count = 0u;

    path_count = 0u;
    list_files(VOLUME);
    for (size_t i = 0u; i < path_count; i++) {
        count += strncmp(paths[i], directory, strlen(directory)) == 0 ? 1u : 0u;
    }
    return count;
}

static bool on_disk(const uint8_t *disk, const void *mark, size_t length)
{
    const uint8_t *const volume_bytes = disk + VOLUME_FIRST * SECTOR;

    for (size_t at = 0u; at + length <= VOLUME_SECTORS * SECTOR; at++) {
        if (volume_bytes[at] == *(const uint8_t *)mark &&
            memcmp(volume_bytes + at, mark, length) == 0) {
            return true;
        }
    }
    return false;
}

/* The records that one copy of the credential store holds, one bit each. */
static uint32_t records_in(const char *directory)
{
    struct fs_file_t file;
    struct fs_dir_t dir;
    struct fs_dirent entry;
    crux_credential_header_t header;
    uint32_t records = 0u;
    char path[64 + sizeof entry.name];

    (void)snprintf(path, sizeof path, VOLUME "/%s", directory);
    fs_dir_t_init(&dir);
    zassert_ok(fs_opendir(&dir, path));
    zassert_ok(fs_readdir(&dir, &entry));
    zassert_ok(fs_closedir(&dir));
    (void)snprintf(path, sizeof path, VOLUME "/%s/%s", directory, entry.name);

    fs_file_t_init(&file);
    zassert_ok(fs_open(&file, path, FS_O_READ), "%s", path);
    zassert_equal(fs_read(&file, slot_file, sizeof slot_file), (ssize_t)sizeof slot_file);
    zassert_ok(fs_close(&file));
    zassert_equal(crux_credential_header_decode(slot_file,
                                                (uint16_t)crux_credential_port_declaration()->basis,
                                                sizeof slot_file, &header),
                  CRUX_CREDENTIAL_HEADER_VALID, "%s", path);

    const uint8_t *const body = slot_file + CRUX_CREDENTIAL_HEADER_BYTES;

    zassert_equal(crux_credential_port_open(slot_file, CRUX_CREDENTIAL_HEADER_BYTES, body,
                                            header.payload_length, header.nonce,
                                            body + header.payload_length, slot_plain),
                  CRUX_CREDENTIAL_OK, "%s", path);
    zassert_true(crux_credential_payload_valid(slot_plain, header.payload_length, &records));
    return records;
}

static void check_boot_records(void)
{
    crux_image_attempt_t stored = {0};
    bool present = false;

    for (uint32_t copy = 0u; copy < CRUX_UPDATE_PORT_COUNTER_COPIES; copy++) {
        uint32_t minimum = 0u;

        zassert_equal(crux_update_port_counter_load(copy, &minimum), CRUX_UPDATE_PORT_COUNTER_OK);
        zassert_equal(minimum, STORED_MINIMUM);
    }
    zassert_true(crux_update_port_record_load(&present, &stored));
    zassert_true(present);
    zassert_equal(stored.slot, attempt.slot);
    zassert_equal(stored.version.major, attempt.version.major);
    zassert_equal(stored.version.build, attempt.version.build);
    zassert_true(stored.requested);
}

static void store_boot_data(void)
{
    /* A pattern in both slots and in everything else outside the volume, then the two records. */
    disk_fill_outside_volume();
    for (uint32_t copy = 0u; copy < CRUX_UPDATE_PORT_COUNTER_COPIES; copy++) {
        zassert_true(crux_update_port_counter_store(copy, STORED_MINIMUM));
    }
    /* The pattern is no record. A clear on such an area starts it. */
    zassert_true(crux_update_port_record_clear());
    zassert_true(crux_update_port_record_store(&attempt));
    check_boot_records();
}

static crux_access_session_t make_the_account(void)
{
    crux_access_session_t session = {0u};
    uint32_t retry_after_ms = 0u;

    zassert_equal(crux_access_provision_first_account(USER, PASSWORD, strlen(PASSWORD),
                                                      "administrator", &origin),
                  CRUX_ACCESS_OK);
    zassert_equal(crux_access_login_password(USER, PASSWORD, strlen(PASSWORD), &origin, &session,
                                             &retry_after_ms),
                  CRUX_ACCESS_OK);
    zassert_equal(crux_access_account_add_key(session, USER, ssh_user_key, sizeof ssh_user_key),
                  CRUX_ACCESS_OK);
    return session;
}

#define RECORD(name) (1u << CRUX_CREDENTIAL_RECORD_##name)

ZTEST_SUITE(factory_reset_boot_data, NULL, NULL, NULL, NULL, NULL);

ZTEST(factory_reset_boot_data, test_a_factory_reset_erases_user_data_and_no_boot_data)
{
    static const char *const marks[] = {SETTING_MARK, APP_MARK, UPLOAD_MARK, LOG_MARK,
                                        CRASH_MARK,   OLD_MARK, OTHER_MARK};
    /* The directories of today, and those of older images. */
    static const char *const emptied[] = {"state/", "update/", "log/",  "crash/",
                                          "app/",   "sftp/",   "logs/", "crashes/"};
    char reason[CRUX_REBOOT_REASON_SIZE] = "";
    crux_reboot_result_t result = CRUX_REBOOT_OK;

    store_boot_data();
    volume_format();
    zassert_equal(crux_framework_start(NULL), CRUX_FRAMEWORK_OK);
    zassert_not_null(strstr(volume_log(), "phase storage access ok"), "%s", volume_log());

    /* One of each kind of data on the volume. */
    const crux_access_session_t session = make_the_account();

    zassert_equal(
        crux_credential_key_ensure(CRUX_CREDENTIAL_RECORD_TLS_KEY, CRUX_CREDENTIAL_KEY_ECDSA_P256),
        CRUX_CREDENTIAL_OK);
    zassert_equal(crux_credential_key_ensure(CRUX_CREDENTIAL_RECORD_SSH_HOST_KEY,
                                             CRUX_CREDENTIAL_KEY_ECDSA_P256),
                  CRUX_CREDENTIAL_OK);
    zassert_ok(settings_save_one("demo/name", SETTING_MARK, strlen(SETTING_MARK)));
    write_file("state", "recipe", APP_MARK);
    write_file("update", "upload.bin", UPLOAD_MARK);
    write_file("crash", "record", CRASH_MARK);
    /* What an older image left in the directories of before. */
    write_file("app", "recipe", OLD_MARK);
    write_file("sftp", "upload.bin", OLD_MARK);
    write_file("logs", "log-0000000001.log", OLD_MARK);
    write_file("crashes", "record", OLD_MARK);
    write_file("other", "note", OTHER_MARK);
    zassert_equal(crux_log_write(CRUX_LOG_INFO, "test", LOG_MARK), CRUX_OK);
    zassert_equal(crux_log_file_sync(20000u), CRUX_OK);

    /* The checks of the end find each of them now, so they can fail there. */
    for (size_t i = 0u; i < ARRAY_SIZE(emptied); i++) {
        zassert_true(files_below(emptied[i]) > 0u, "%s", emptied[i]);
    }
    zassert_true(files_below("settings/cfg") > 0u);
    zassert_equal(records_in("secure-a"),
                  RECORD(ACCOUNTS) | RECORD(TLS_KEY) | RECORD(SSH_HOST_KEY));
    zassert_equal(records_in("secure-b"),
                  RECORD(ACCOUNTS) | RECORD(TLS_KEY) | RECORD(SSH_HOST_KEY));
    memcpy(sealed_account, slot_file + CRUX_CREDENTIAL_HEADER_BYTES, sizeof sealed_account);
    zassert_ok(emmc_sim_read_persistent(0u, disk_before, DISK_SECTORS));
    zassert_true(on_disk(disk_before, sealed_account, sizeof sealed_account));
    for (size_t i = 0u; i < ARRAY_SIZE(marks); i++) {
        zassert_true(on_disk(disk_before, marks[i], strlen(marks[i])), "%s", marks[i]);
    }

    /* The factory reset, as the serial command asks for it. */
    zassert_true(crux_framework_factory_reset_ask(crux_framework_reboot_port_factory_reset(),
                                                  session, &result, reason));
    zassert_equal(result, CRUX_REBOOT_OK, "%s", reason);
    zassert_ok(k_sem_take(&device_reset, RESET_WAIT), "%s", volume_log());
    zassert_not_null(strstr(volume_log(), "factory reset done"), "%s", volume_log());

    /* The next start of the device sees the medium only. */
    zassert_ok(fs_unmount(volume()));
    emmc_sim_power_on();
    zassert_ok(emmc_sim_read_persistent(0u, disk_after, DISK_SECTORS));
    zassert_ok(fs_mount(volume()));

    /* The boot data: every byte outside the volume, and the records as the agent reads them. */
    zassert_mem_equal(disk_after, disk_before, VOLUME_FIRST * SECTOR);
    zassert_mem_equal(disk_after + (VOLUME_FIRST + VOLUME_SECTORS) * SECTOR,
                      disk_before + (VOLUME_FIRST + VOLUME_SECTORS) * SECTOR,
                      (DISK_SECTORS - VOLUME_FIRST - VOLUME_SECTORS) * SECTOR);
    check_boot_records();

    /* User data: files, settings, and the account with its password hash and its SSH key. */
    for (size_t i = 0u; i < ARRAY_SIZE(emptied); i++) {
        zassert_equal(files_below(emptied[i]), 0u, "%s", emptied[i]);
    }
    zassert_equal(files_below("settings/"), 0u);
    zassert_equal(records_in("secure-a") & RECORD(ACCOUNTS), 0u);
    zassert_equal(records_in("secure-b") & RECORD(ACCOUNTS), 0u);

    /* What stays on the volume today (README.md): the private keys of the device, and a file
     * outside the framework's directories. A change of either is a change of the table. */
    zassert_equal(records_in("secure-a"), RECORD(TLS_KEY) | RECORD(SSH_HOST_KEY));
    zassert_equal(records_in("secure-b"), RECORD(TLS_KEY) | RECORD(SSH_HOST_KEY));
    zassert_equal(files_below("other/"), 1u);
    zassert_equal(files_below("secure-"), 2u);
    zassert_equal(path_count, 3u, "a file that the table does not name");

    /* A removed file is no longer in the file system, but its bytes can still be on the medium.
     * This is reported and not judged: it depends on the blocks that LittleFS used since. */
    for (size_t i = 0u; i < ARRAY_SIZE(marks); i++) {
        TC_PRINT("%s: bytes %s\n", marks[i],
                 on_disk(disk_after, marks[i], strlen(marks[i])) ? "still on the medium" : "gone");
    }
    TC_PRINT("sealed account: bytes %s\n",
             on_disk(disk_after, sealed_account, sizeof sealed_account) ? "still on the medium"
                                                                        : "gone");
}
