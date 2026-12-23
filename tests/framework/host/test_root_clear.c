/* SPDX-License-Identifier: Apache-2.0 */

/* The factory reset of a root (framework/src/root_clear.c), against a fake storage port that holds
 * the root's directory as a tree in memory. The tree holds what a Crux File listing hides: a
 * subdirectory, a name that Crux File cannot decode, and an entry whose removal is refused. */

#include "root_clear.h"
#include "storage_port.h"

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
            printf("%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition);                   \
        }                                                                                          \
    } while (0)

#define FAKE_ENTRIES_MAX 1100u
#define FAKE_PATH_MAX 600u
#define FAKE_ROOT STORAGE_PORT_FILES_ROOT

/* One entry below the root's directory: its path relative to it, "/" between names. */
struct fake_entry {
    char path[FAKE_PATH_MAX];
    bool directory;
    bool refused; /* the file system refuses to remove it */
    bool used;
};

/* present: the root's directory is on the volume; listing: what a listing answers when not
 * STORAGE_PORT_OK (a volume that is not mounted, a root entry that is not a directory). */
static struct {
    bool present;
    storage_port_status_t listing;
    struct fake_entry entries[FAKE_ENTRIES_MAX];
    size_t removed;
    bool root_removed;  /* a call tried to remove the root's directory itself */
    bool outside;       /* a call named a path that leaves the root */
    bool other_root;    /* a call named a root other than FAKE_ROOT */
    const char *served; /* when set, every listing answers this name, as a broken volume could */
    size_t regrow;      /* entries added after each removal, as a volume that keeps refilling */
    size_t grown;
} fake;

static void fake_reset(void)
{
    memset(&fake, 0, sizeof fake);
    fake.present = true;
    fake.listing = STORAGE_PORT_OK;
}

static struct fake_entry *fake_add(const char *path, bool directory)
{
    for (size_t i = 0u; i < FAKE_ENTRIES_MAX; i++) {
        if (!fake.entries[i].used) {
            (void)snprintf(fake.entries[i].path, sizeof fake.entries[i].path, "%s", path);
            fake.entries[i].directory = directory;
            fake.entries[i].refused = false;
            fake.entries[i].used = true;
            return &fake.entries[i];
        }
    }
    return NULL;
}

static size_t fake_count(void)
{
    size_t count = 0u;

    for (size_t i = 0u; i < FAKE_ENTRIES_MAX; i++) {
        count += fake.entries[i].used ? 1u : 0u;
    }
    return count;
}

static struct fake_entry *fake_find(const char *path)
{
    for (size_t i = 0u; i < FAKE_ENTRIES_MAX; i++) {
        if (fake.entries[i].used && strcmp(fake.entries[i].path, path) == 0) {
            return &fake.entries[i];
        }
    }
    return NULL;
}

/* Whether entry is directly inside the directory parent ("" for the root's directory). */
static bool fake_child_of(const struct fake_entry *entry, const char *parent)
{
    const size_t length = strlen(parent);
    const char *rest = entry->path;

    if (length > 0u) {
        if (strncmp(entry->path, parent, length) != 0 || entry->path[length] != '/') {
            return false;
        }
        rest = entry->path + length + 1u;
    }
    return strchr(rest, '/') == NULL;
}

static void fake_note_path(int root, const char *relative)
{
    if (root != (int)FAKE_ROOT) {
        fake.other_root = true;
    }
    if (relative[0] == '/' || strstr(relative, "..") != NULL || strstr(relative, "./") != NULL) {
        fake.outside = true;
    }
}

/* The storage port's native listing, as storage_mount.c does it: every entry of any type and any
 * name, "." and ".." left out. */
storage_port_status_t crux_framework_storage_port_first_entry(int root, const char *relative,
                                                              char *name, unsigned long capacity,
                                                              _Bool *directory, _Bool *end)
{
    fake_note_path(root, relative);
    if (relative[0] == '\0' && !fake.present) {
        return STORAGE_PORT_ERR_ABSENT;
    }
    if (fake.listing != STORAGE_PORT_OK) {
        return fake.listing;
    }
    if (relative[0] != '\0') {
        const struct fake_entry *self = fake_find(relative);

        if (self == NULL || !self->directory) {
            return STORAGE_PORT_ERR_IO;
        }
    }
    if (fake.served != NULL) {
        (void)snprintf(name, capacity, "%s", fake.served);
        *directory = false;
        *end = false;
        return STORAGE_PORT_OK;
    }
    for (size_t i = 0u; i < FAKE_ENTRIES_MAX; i++) {
        if (fake.entries[i].used && fake_child_of(&fake.entries[i], relative)) {
            const char *leaf = strrchr(fake.entries[i].path, '/');

            leaf = leaf == NULL ? fake.entries[i].path : leaf + 1;
            if (strlen(leaf) >= capacity) {
                return STORAGE_PORT_ERR_IO;
            }
            (void)snprintf(name, capacity, "%s", leaf);
            *directory = fake.entries[i].directory;
            *end = false;
            return STORAGE_PORT_OK;
        }
    }
    *end = true;
    return STORAGE_PORT_OK;
}

/* The native removal of one file or empty directory, as fs_unlink() does it. */
storage_port_status_t crux_framework_storage_port_remove_entry(int root, const char *relative)
{
    fake_note_path(root, relative);
    if (relative[0] == '\0') {
        fake.root_removed = true;
        return STORAGE_PORT_ERR_IO;
    }
    struct fake_entry *entry = fake_find(relative);

    if (entry == NULL || entry->refused) {
        return STORAGE_PORT_ERR_IO;
    }
    if (entry->directory) {
        for (size_t i = 0u; i < FAKE_ENTRIES_MAX; i++) {
            if (fake.entries[i].used && fake_child_of(&fake.entries[i], relative)) {
                return STORAGE_PORT_ERR_IO; /* not empty */
            }
        }
    }
    entry->used = false;
    fake.removed++;
    for (size_t i = 0u; i < fake.regrow; i++) {
        char path[32];

        (void)snprintf(path, sizeof path, "grown%zu", fake.grown++);
        (void)fake_add(path, false);
    }
    return STORAGE_PORT_OK;
}

static void an_empty_directory_is_reset_without_a_removal(void)
{
    fake_reset();
    CHECK(crux_framework_root_reset(FAKE_ROOT));
    CHECK(fake.removed == 0u && !fake.root_removed);
}

static void files_with_names_that_crux_file_hides_are_removed(void)
{
    fake_reset();
    (void)fake_add("plain", false);
    (void)fake_add("UPPER CASE", false);
    (void)fake_add("x~1", false);
    (void)fake_add(".hidden", false);
    CHECK(crux_framework_root_reset(FAKE_ROOT));
    CHECK(fake_count() == 0u && fake.removed == 4u);
    CHECK(!fake.root_removed && !fake.outside && !fake.other_root);
}

static void subdirectories_are_removed_from_the_bottom_up(void)
{
    fake_reset();
    (void)fake_add("old", true);
    (void)fake_add("old/x", false);
    (void)fake_add("old/deep", true);
    (void)fake_add("old/deep/y", false);
    (void)fake_add("old/deep/deeper", true);
    (void)fake_add("old/deep/deeper/z", false);
    (void)fake_add("empty", true);
    (void)fake_add("top", false);
    CHECK(crux_framework_root_reset(FAKE_ROOT));
    CHECK(fake_count() == 0u && fake.removed == 8u);
    CHECK(!fake.root_removed && !fake.outside && !fake.other_root);

    /* The application data root is walked as the root it is. */
    fake_reset();
    (void)fake_add("plain", false);
    (void)crux_framework_root_reset(STORAGE_PORT_APP_ROOT);
    CHECK(fake.other_root);
}

static void a_refused_removal_fails_the_reset(void)
{
    fake_reset();
    (void)fake_add("old", true);
    struct fake_entry *stuck = fake_add("old/locked", false);

    stuck->refused = true;
    (void)fake_add("old/other", false);
    CHECK(!crux_framework_root_reset(FAKE_ROOT));
    CHECK(fake_find("old/locked") != NULL && fake_find("old") != NULL);
    /* Once the file system lets the entry go, a repeated reset finishes the partial one. */
    stuck->refused = false;
    CHECK(crux_framework_root_reset(FAKE_ROOT));
    CHECK(fake_count() == 0u && !fake.root_removed);

    fake_reset();
    stuck = fake_add("empty", true);
    stuck->refused = true;
    CHECK(!crux_framework_root_reset(FAKE_ROOT));
}

static void a_missing_directory_has_nothing_to_remove(void)
{
    fake_reset();
    fake.present = false;
    CHECK(crux_framework_root_reset(FAKE_ROOT));
    CHECK(fake.removed == 0u);
}

static void a_directory_that_cannot_be_listed_fails_the_reset(void)
{
    fake_reset();
    (void)fake_add("plain", false);
    fake.listing = STORAGE_PORT_ERR_IO;
    CHECK(!crux_framework_root_reset(FAKE_ROOT));
    CHECK(fake.removed == 0u);
}

static void exactly_the_bound_of_entries_is_removed(void)
{
    char path[32];

    CHECK(ROOT_CLEAR_ENTRIES_MAX == 1024u);
    fake_reset();
    (void)fake_add("d", true);
    for (size_t i = 1u; i < ROOT_CLEAR_ENTRIES_MAX; i++) {
        (void)snprintf(path, sizeof path, "d/f%zu", i);
        (void)fake_add(path, false);
    }
    CHECK(fake_count() == ROOT_CLEAR_ENTRIES_MAX);
    CHECK(crux_framework_root_reset(FAKE_ROOT));
    CHECK(fake_count() == 0u);

    fake_reset();
    for (size_t i = 0u; i <= ROOT_CLEAR_ENTRIES_MAX; i++) {
        (void)snprintf(path, sizeof path, "f%zu", i);
        (void)fake_add(path, false);
    }
    CHECK(!crux_framework_root_reset(FAKE_ROOT));
    CHECK(fake.removed == ROOT_CLEAR_ENTRIES_MAX && fake_count() == 1u);
    /* The operator repeats the reset, on the state the first one left. */
    CHECK(crux_framework_root_reset(FAKE_ROOT));
    CHECK(fake_count() == 0u && !fake.root_removed && !fake.outside);
}

static void a_directory_that_keeps_refilling_fails_at_the_bound(void)
{
    fake_reset();
    (void)fake_add("f", false);
    fake.regrow = 1u;
    CHECK(!crux_framework_root_reset(FAKE_ROOT));
    CHECK(fake.removed == ROOT_CLEAR_ENTRIES_MAX);
}

static void a_name_that_leaves_the_root_is_never_used(void)
{
    static const char *const names[] = {"..", ".", "a/../../b", "/etc", ""};

    for (size_t i = 0u; i < sizeof names / sizeof names[0]; i++) {
        fake_reset();
        (void)fake_add("plain", false);
        fake.served = names[i];
        CHECK(!crux_framework_root_reset(FAKE_ROOT));
        CHECK(fake.removed == 0u && !fake.outside);
    }
}

static void a_path_too_long_for_the_walk_fails_the_reset(void)
{
    char path[FAKE_PATH_MAX];
    char name[64];

    fake_reset();
    path[0] = '\0';
    /* Directories of 49 characters each, nested until the path reaches ROOT_CLEAR_PATH_MAX. */
    memset(name, 'd', 49u);
    name[49] = '\0';
    for (size_t depth = 0u; strlen(path) < ROOT_CLEAR_PATH_MAX; depth++) {
        const size_t length = strlen(path);

        (void)snprintf(path + length, sizeof path - length, "%s%s", depth == 0u ? "" : "/", name);
        (void)fake_add(path, true);
    }
    CHECK(!crux_framework_root_reset(FAKE_ROOT));
    CHECK(fake.removed == 0u && fake_count() > 0u);
}

int main(void)
{
    an_empty_directory_is_reset_without_a_removal();
    files_with_names_that_crux_file_hides_are_removed();
    subdirectories_are_removed_from_the_bottom_up();
    a_refused_removal_fails_the_reset();
    a_missing_directory_has_nothing_to_remove();
    a_directory_that_cannot_be_listed_fails_the_reset();
    exactly_the_bound_of_entries_is_removed();
    a_directory_that_keeps_refilling_fails_at_the_bound();
    a_name_that_leaves_the_root_is_never_used();
    a_path_too_long_for_the_walk_fails_the_reset();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
