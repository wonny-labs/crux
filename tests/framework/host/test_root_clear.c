/* SPDX-License-Identifier: Apache-2.0 */

/* The removal of every file of a Crux File root at a factory reset (framework/src/root_clear.c),
 * against a fake Crux File that holds one flat root in memory and a fake storage port. */

#include "root_clear.h"
#include "storage_port.h"

#include <crux/file.h>

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

static int checks;
static int failures;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        checks++;                                                                                  \
        if (!(condition)) {                                                                        \
            failures++;                                                                            \
            printf("%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition);                  \
        }                                                                                          \
    } while (0)

#define FAKE_FILES_MAX 1100u
#define FAKE_ROOT STORAGE_PORT_FILES_ROOT

/* The fake root: a count of files named f0, f1, ...; the next listing starts at the first left.
 * directory: the root's directory is on the volume; bind_result: what a bind of an existing
 * directory answers when not STORAGE_PORT_OK (an entry that is not a directory, a refused path). */
static struct {
    bool directory;
    storage_port_status_t bind_result;
    size_t binds;
    bool bound;
    size_t files;
    size_t removed;
    bool listing_open;
    bool removed_while_listing;
    crux_file_result_t open_result;
    crux_file_result_t read_result;
    crux_file_result_t remove_result;
    size_t remove_fails_after;
    size_t files_added_per_removal;
} fake;

struct crux_file_dir {
    int unused;
};

static struct crux_file_dir listing;

/* A bound root with files; a test that needs another state sets it afterwards. */
static void fake_reset(size_t files)
{
    memset(&fake, 0, sizeof fake);
    fake.directory = true;
    fake.bind_result = STORAGE_PORT_OK;
    fake.bound = true;
    fake.files = files;
    fake.remove_fails_after = FAKE_FILES_MAX * 2u;
}

/* The storage port's bind of an existing directory, as storage_mount.c does it: it creates nothing,
 * and a root that is already bound answers STORAGE_PORT_ERR_ALREADY_BOUND. */
storage_port_status_t crux_framework_storage_port_reset_bind(int root)
{
    fake.binds++;
    if (root != (int)FAKE_ROOT) {
        return STORAGE_PORT_ERR_BIND;
    }
    if (!fake.directory) {
        return STORAGE_PORT_ERR_ABSENT;
    }
    if (fake.bound) {
        return STORAGE_PORT_ERR_ALREADY_BOUND;
    }
    if (fake.bind_result != STORAGE_PORT_OK) {
        return fake.bind_result;
    }
    fake.bound = true;
    return STORAGE_PORT_OK;
}

crux_file_result_t crux_file_dir_open(crux_file_root_t root, crux_file_dir_t **out)
{
    if (root != FAKE_ROOT || out == NULL) {
        return CRUX_FILE_ERR_INVALID_ARGUMENT;
    }
    if (!fake.bound) {
        return CRUX_FILE_ERR_NOT_READY;
    }
    if (fake.open_result != CRUX_FILE_OK) {
        return fake.open_result;
    }
    fake.listing_open = true;
    *out = &listing;
    return CRUX_FILE_OK;
}

crux_file_result_t crux_file_dir_read(crux_file_dir_t *dir, char *name, size_t capacity,
                                      crux_file_info_t *info, bool *end)
{
    if (dir != &listing || name == NULL || capacity < 64u || info == NULL || end == NULL) {
        return CRUX_FILE_ERR_INVALID_ARGUMENT;
    }
    if (fake.read_result != CRUX_FILE_OK) {
        return fake.read_result;
    }
    *end = fake.files == 0u;
    if (!*end) {
        (void)snprintf(name, capacity, "f%zu", fake.removed);
        info->size = 1u;
    }
    return CRUX_FILE_OK;
}

crux_file_result_t crux_file_dir_close(crux_file_dir_t **dir)
{
    if (dir == NULL || *dir != &listing) {
        return CRUX_FILE_ERR_INVALID_ARGUMENT;
    }
    fake.listing_open = false;
    *dir = NULL;
    return CRUX_FILE_OK;
}

crux_file_result_t crux_file_remove_at(crux_file_root_t root, const char *name)
{
    char expected[16];

    if (fake.listing_open) {
        fake.removed_while_listing = true;
    }
    (void)snprintf(expected, sizeof expected, "f%zu", fake.removed);
    if (root != FAKE_ROOT || name == NULL || strcmp(name, expected) != 0 || fake.files == 0u) {
        return CRUX_FILE_ERR_NOT_FOUND;
    }
    if (fake.removed >= fake.remove_fails_after) {
        return fake.remove_result;
    }
    fake.files--;
    fake.removed++;
    fake.files += fake.files_added_per_removal;
    return CRUX_FILE_OK;
}

static void an_empty_root_is_empty(void)
{
    fake_reset(0u);
    CHECK(crux_framework_root_clear(FAKE_ROOT) == ROOT_CLEAR_EMPTY);
}

static void every_file_is_removed_with_the_listing_closed(void)
{
    fake_reset(5u);
    CHECK(crux_framework_root_clear(FAKE_ROOT) == ROOT_CLEAR_EMPTY);
    CHECK(fake.files == 0u && fake.removed == 5u);
    CHECK(!fake.removed_while_listing && !fake.listing_open);
}

/* The bound counts removals: exactly the bound of files is removed, and the root then reads empty. */
static void exactly_the_bound_of_files_is_removed_and_the_root_is_empty(void)
{
    CHECK(ROOT_CLEAR_FILES_MAX == 1024u);
    fake_reset(ROOT_CLEAR_FILES_MAX);
    CHECK(crux_framework_root_clear(FAKE_ROOT) == ROOT_CLEAR_EMPTY);
    CHECK(fake.files == 0u && fake.removed == ROOT_CLEAR_FILES_MAX);
}

static void more_files_than_the_bound_fail_and_say_so(void)
{
    fake_reset(ROOT_CLEAR_FILES_MAX + 1u);
    CHECK(crux_framework_root_clear(FAKE_ROOT) == ROOT_CLEAR_FAILED);
    CHECK(fake.files == 1u);
}

/* A file that appears while the root is emptied (an upload) is removed too, within the bound. */
static void a_file_that_keeps_coming_back_fails_at_the_bound(void)
{
    fake_reset(1u);
    fake.files_added_per_removal = 1u;
    CHECK(crux_framework_root_clear(FAKE_ROOT) == ROOT_CLEAR_FAILED);
    CHECK(fake.removed == ROOT_CLEAR_FILES_MAX);
}

static void an_unbound_root_is_reported_as_unbound(void)
{
    fake_reset(3u);
    fake.bound = false;
    CHECK(crux_framework_root_clear(FAKE_ROOT) == ROOT_CLEAR_UNBOUND);
    CHECK(crux_framework_root_clear(FAKE_ROOT + 1u) == ROOT_CLEAR_UNBOUND);
    CHECK(fake.files == 3u);
}

static void a_listing_or_removal_error_fails(void)
{
    fake_reset(3u);
    fake.open_result = CRUX_FILE_ERR_NO_RESOURCES;
    CHECK(crux_framework_root_clear(FAKE_ROOT) == ROOT_CLEAR_FAILED);

    fake_reset(3u);
    fake.read_result = CRUX_FILE_ERR_IO;
    CHECK(crux_framework_root_clear(FAKE_ROOT) == ROOT_CLEAR_FAILED);
    CHECK(!fake.listing_open);

    /* An SFTP session that holds the file open (crux_file_remove_at() gives INVALID_STATE). */
    fake_reset(3u);
    fake.remove_fails_after = 1u;
    fake.remove_result = CRUX_FILE_ERR_INVALID_STATE;
    CHECK(crux_framework_root_clear(FAKE_ROOT) == ROOT_CLEAR_FAILED);
    CHECK(fake.files == 2u);
}

/* A factory reset in an image that bound the root at start: the files go. */
static void a_reset_empties_a_root_that_the_image_bound(void)
{
    fake_reset(3u);
    CHECK(crux_framework_root_reset(FAKE_ROOT));
    CHECK(fake.files == 0u);
}

/* An image that never bound the root (an image without SFTP, or without an application) on a volume
 * where an earlier image left files: the reset binds the existing directory and removes them. */
static void a_reset_removes_files_that_an_earlier_image_left(void)
{
    fake_reset(3u);
    fake.bound = false;
    CHECK(crux_framework_root_reset(FAKE_ROOT));
    CHECK(fake.bound && fake.files == 0u && fake.removed == 3u);
}

/* No directory on the volume: nothing to remove, and nothing is created. */
static void a_reset_without_the_directory_has_nothing_to_remove(void)
{
    fake_reset(0u);
    fake.bound = false;
    fake.directory = false;
    CHECK(crux_framework_root_reset(FAKE_ROOT));
    CHECK(!fake.bound && !fake.directory && fake.binds == 1u);
}

/* A directory that cannot be bound (an entry "sftp" that is a file) or read fails the reset. */
static void a_reset_fails_when_the_root_cannot_be_bound_or_emptied(void)
{
    fake_reset(3u);
    fake.bound = false;
    fake.bind_result = STORAGE_PORT_ERR_BIND;
    CHECK(!crux_framework_root_reset(FAKE_ROOT));
    CHECK(fake.files == 3u);

    fake_reset(3u);
    fake.read_result = CRUX_FILE_ERR_IO;
    CHECK(!crux_framework_root_reset(FAKE_ROOT));

    fake_reset(ROOT_CLEAR_FILES_MAX + 1u);
    CHECK(!crux_framework_root_reset(FAKE_ROOT));
}

int main(void)
{
    an_empty_root_is_empty();
    every_file_is_removed_with_the_listing_closed();
    exactly_the_bound_of_files_is_removed_and_the_root_is_empty();
    more_files_than_the_bound_fail_and_say_so();
    a_file_that_keeps_coming_back_fails_at_the_bound();
    an_unbound_root_is_reported_as_unbound();
    a_listing_or_removal_error_fails();
    a_reset_empties_a_root_that_the_image_bound();
    a_reset_removes_files_that_an_earlier_image_left();
    a_reset_without_the_directory_has_nothing_to_remove();
    a_reset_fails_when_the_root_cannot_be_bound_or_emptied();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
