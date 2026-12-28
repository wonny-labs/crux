/* SPDX-License-Identifier: Apache-2.0 */
/* Known secrets never reach the stored files. This runs Access's own secret suite through the real
 * provider, the core and the store over the in-memory File fake. That suite reaches every port
 * event with known passwords, keys and a password typed into the name field. The files are then
 * searched for each secret and for every salt and verifier left in the account table. */
#include "fake_file.h"
#include "joined.h"

#include <crux/security_event_store.h>

int access_secrets_main(void);

#define ROOT ((crux_file_root_t)1)
#define KNOWN_TEXT "known-secret"
/* The fill bytes of the known keys in tests/access/secrets.c. */
#define KEY_ONE_BYTE 0xDEu
#define KEY_TWO_BYTE 0xCAu
#define WINDOW 8u
#define STORED_MAX (256u * 1024u)

static char stored[STORED_MAX];

static bool contains(const void *haystack, size_t haystack_size, const void *needle,
                     size_t needle_size)
{
    const uint8_t *bytes = haystack;
    if (haystack_size < needle_size) {
        return false;
    }
    for (size_t offset = 0; offset <= haystack_size - needle_size; ++offset) {
        if (memcmp(&bytes[offset], needle, needle_size) == 0) {
            return true;
        }
    }
    return false;
}

static size_t lines_seen;

static void drain_after_event(void *context)
{
    (void)context;
    lines_seen += event_test_drain_all();
}

/* Every store file, oldest first, one after the other. */
static size_t read_all_files(void)
{
    size_t total = 0;
    for (uint32_t number = 1; number < 1000u; ++number) {
        char name[64];
        (void)snprintf(name, sizeof(name), "events-%010lu.log", (unsigned long)number);
        crux_file_t *file = NULL;
        if (crux_file_open_at(ROOT, name, CRUX_FILE_READ, &file) != CRUX_FILE_OK) {
            break;
        }
        size_t count = 0;
        CHECK(crux_file_read(file, &stored[total], STORED_MAX - 1u - total, &count) ==
              CRUX_FILE_OK);
        total += count;
        (void)crux_file_close(&file);
    }
    stored[total] = '\0';
    return total;
}

int main(void)
{
    event_test_boot();
    crux_file_fake_reset();
    CHECK(crux_file_fake_bind_root(ROOT, "/volume/events") == CRUX_FILE_OK);
    CHECK(crux_security_event_store_attach(ROOT) == CRUX_OK);
    joined_port_hook(drain_after_event, NULL);
    (void)access_secrets_main();
    joined_port_hook(NULL, NULL);

    crux_security_event_stats_t stats = event_test_stats();
    CHECK(stats.sink_errors == 0u);
    CHECK(stats.dropped == 0u);
    size_t size = read_all_files();
    size_t lines = 0;
    for (size_t index = 0; index < size; ++index) {
        lines += stored[index] == '\n' ? 1u : 0u;
    }
    /* It really ran through the store: every line is in the files, and there are many. */
    CHECK(lines_seen > 60u);
    CHECK(lines == lines_seen);

    uint8_t key_one[WINDOW];
    uint8_t key_two[WINDOW];
    memset(key_one, KEY_ONE_BYTE, sizeof(key_one));
    memset(key_two, KEY_TWO_BYTE, sizeof(key_two));
    CHECK(!contains(stored, size, KNOWN_TEXT, strlen(KNOWN_TEXT)));
    CHECK(strstr(stored, "secret") == NULL);
    CHECK(strstr(stored, "password-") == NULL);
    CHECK(!contains(stored, size, key_one, sizeof(key_one)));
    CHECK(!contains(stored, size, key_two, sizeof(key_two)));
    for (size_t index = 0; index < crux_access_state.table.count; ++index) {
        const access_account_t *account = &crux_access_state.table.accounts[index];
        CHECK(!contains(stored, size, account->salt, WINDOW));
        CHECK(!contains(stored, size, account->derived, WINDOW));
    }
    int access_status = access_test_finish("Security event store secret absence");
    int event_status = event_test_finish("Security event store secret absence, support");
    return access_status != 0 || event_status != 0 ? 1 : 0;
}
