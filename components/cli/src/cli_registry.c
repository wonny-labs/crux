/* SPDX-License-Identifier: Apache-2.0 */
#include "cli_internal.h"

#include <string.h>

/* A composition's tables. The built-in commands always come before them. */
typedef struct {
    const crux_cli_command_t *const *tables;
    const size_t *counts;
    size_t table_count;
} table_set_t;

static struct {
    table_set_t set;
    const char *password_rule;
    crux_cli_guard_t guard;
    bool ready;
} registry;

#ifdef CRUX_CLI_TESTING
void crux_cli_test_reset(void);
void crux_cli_test_reset(void)
{
    memset(&registry, 0, sizeof(registry));
}
#endif

static bool is_word_char(char value)
{
    return (value >= 'a' && value <= 'z') || (value >= '0' && value <= '9') || value == '-';
}

/* The number of words in a well-formed name, or zero. */
static size_t name_words(const char *name)
{
    if (name == NULL) {
        return 0;
    }
    size_t words = 0;
    size_t index = 0;
    for (;;) {
        size_t start = index;
        while (is_word_char(name[index])) {
            index += 1;
        }
        if (index == start) {
            return 0;
        }
        words += 1;
        if (name[index] == '\0') {
            return words;
        }
        if (name[index] != ' ' || words == 2) {
            return 0;
        }
        index += 1;
    }
}

static bool is_printable_line(const char *text)
{
    if (text == NULL) {
        return false;
    }
    for (const char *byte = text; *byte != '\0'; ++byte) {
        if ((unsigned char)*byte < 0x20u || (unsigned char)*byte > 0x7Eu) {
            return false;
        }
    }
    return true;
}

static bool access_class_is_valid(const crux_cli_command_t *command)
{
    switch (command->access_class) {
    case CRUX_CLI_ACCESS_SESSION:
        return command->permission == NULL;
    case CRUX_CLI_ACCESS_PERMISSION:
        return command->permission != NULL && command->permission[0] != '\0' &&
               strlen(command->permission) <= CRUX_ACCESS_PERMISSION_MAX;
    case CRUX_CLI_ACCESS_INVALID:
        break;
    }
    return false;
}

static bool flags_are_valid(uint8_t flags)
{
    const unsigned channels = CRUX_CLI_CHANNEL_SERIAL | CRUX_CLI_CHANNEL_SSH;
    const unsigned known = channels | CRUX_CLI_FLAG_INTERACTIVE | CRUX_CLI_FLAG_FORCED_CHANGE_OK;
    return (flags & ~known) == 0 && (flags & channels) != 0;
}

static bool command_is_valid(const crux_cli_command_t *command)
{
    size_t words = name_words(command->name);
    return words != 0 && is_printable_line(command->summary) && access_class_is_valid(command) &&
           command->min_args <= command->max_args &&
           words + command->max_args <= CRUX_CLI_TOKENS_MAX && flags_are_valid(command->flags) &&
           command->handler != NULL;
}

/* The same name, or a one-word name that is also the first word of a two-word name. */
static bool names_clash(const char *first, const char *second)
{
    size_t first_length = strlen(first);
    size_t second_length = strlen(second);
    if (first_length > second_length) {
        return names_clash(second, first);
    }
    if (memcmp(first, second, first_length) != 0) {
        return false;
    }
    return first_length == second_length || second[first_length] == ' ';
}

/* The command at an index over the built-ins and then the tables, or NULL past the last. *table is
 * its table, and stays unchanged for a built-in. */
static const crux_cli_command_t *command_at(const table_set_t *set, size_t index, size_t *table)
{
    if (index < crux_cli_builtin_command_count) {
        return &crux_cli_builtin_commands[index];
    }
    index -= crux_cli_builtin_command_count;
    for (size_t current = 0; current < set->table_count; ++current) {
        if (index < set->counts[current]) {
            *table = current;
            return &set->tables[current][index];
        }
        index -= set->counts[current];
    }
    return NULL;
}

const crux_cli_command_t *crux_cli_registry_at(size_t index)
{
    size_t table = 0;
    return command_at(&registry.set, index, &table);
}

/* The first table that is missing although it has commands, or table_count. */
static size_t first_missing_table(const table_set_t *set)
{
    size_t table = 0;
    while (table < set->table_count && (set->counts[table] == 0 || set->tables[table] != NULL)) {
        table += 1;
    }
    return table;
}

/* True when every command is valid and none clashes with an earlier one. Otherwise *failed is the
 * first table that breaks this. */
static bool tables_are_valid(const table_set_t *set, size_t *failed)
{
    /* The commands before a missing table are still checked, so that the first fault is named. */
    const table_set_t present = {set->tables, set->counts, first_missing_table(set)};
    const crux_cli_command_t *command;
    size_t table = 0;
    for (size_t index = 0; (command = command_at(&present, index, &table)) != NULL; ++index) {
        bool valid = command_is_valid(command);
        for (size_t earlier = 0; valid && earlier < index; ++earlier) {
            size_t unused = 0;
            valid = !names_clash(command_at(&present, earlier, &unused)->name, command->name);
        }
        if (!valid) {
            *failed = table;
            return false;
        }
    }
    *failed = present.table_count;
    return present.table_count == set->table_count;
}

crux_cli_result_t crux_cli_check(const crux_cli_command_t *const *tables, const size_t *counts,
                                 size_t table_count, size_t *failed_table)
{
    const table_set_t set = {tables, counts, table_count};
    size_t failed = table_count;
    if ((table_count == 0 || (tables != NULL && counts != NULL)) &&
        tables_are_valid(&set, &failed)) {
        return CRUX_CLI_OK;
    }
    if (failed_table != NULL) {
        *failed_table = failed;
    }
    return CRUX_CLI_ERR_INVALID_ARGUMENT;
}

crux_cli_result_t crux_cli_init(const crux_cli_command_t *const *tables, const size_t *counts,
                                size_t table_count)
{
    if (registry.ready || crux_cli_check(tables, counts, table_count, NULL) != CRUX_CLI_OK) {
        return CRUX_CLI_ERR_INVALID_ARGUMENT;
    }
    registry.set.tables = tables;
    registry.set.counts = counts;
    registry.set.table_count = table_count;
    registry.ready = true;
    return CRUX_CLI_OK;
}

crux_cli_result_t crux_cli_set_guard(crux_cli_guard_t guard)
{
    if (guard == NULL || registry.guard != NULL || registry.ready) {
        return CRUX_CLI_ERR_INVALID_ARGUMENT;
    }
    registry.guard = guard;
    return CRUX_CLI_OK;
}

bool crux_cli_registry_guard_allows(const crux_cli_command_t *command)
{
    return registry.guard == NULL || registry.guard(command);
}

crux_cli_result_t crux_cli_set_password_rule(const char *text)
{
    if (text != NULL && !is_printable_line(text)) {
        return CRUX_CLI_ERR_INVALID_ARGUMENT;
    }
    registry.password_rule = text;
    return CRUX_CLI_OK;
}

const char *crux_cli_registry_password_rule(void)
{
    return registry.password_rule;
}

bool crux_cli_registry_ready(void)
{
    return registry.ready;
}

/* Tokens may hold anything, so a name is compared word by word. */
static bool name_matches(const char *name, const char *const *tokens, size_t count, size_t *words)
{
    const char *space = strchr(name, ' ');
    if (space == NULL) {
        *words = 1;
        return strcmp(name, tokens[0]) == 0;
    }
    *words = 2;
    size_t first_length = (size_t)(space - name);
    return count >= 2 && strlen(tokens[0]) == first_length &&
           memcmp(name, tokens[0], first_length) == 0 && strcmp(space + 1, tokens[1]) == 0;
}

const crux_cli_command_t *crux_cli_registry_find(const char *const *tokens, size_t count,
                                                 size_t *words)
{
    const crux_cli_command_t *command;
    for (size_t index = 0; (command = crux_cli_registry_at(index)) != NULL; ++index) {
        /* Init refused overlaps, so at most one name can match. */
        if (name_matches(command->name, tokens, count, words)) {
            return command;
        }
    }
    return NULL;
}
