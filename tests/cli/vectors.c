/* SPDX-License-Identifier: Apache-2.0 */
/* The cases of command_vectors.txt, which the build's command check reads too. Its header describes
 * the format. */
#include "cli_session_test.h"

#include <stdlib.h>

#define TABLES_MAX 4u
#define COMMANDS_MAX 4u
#define TEXT_MAX 80u
#define LINE_BYTES 512

typedef struct {
    char name[TEXT_MAX];
    char summary[TEXT_MAX];
    char permission[TEXT_MAX];
} texts_t;

static struct {
    char name[TEXT_MAX];
    bool open;
    bool accept;
    size_t failed;
    crux_cli_command_t commands[TABLES_MAX][COMMANDS_MAX];
    texts_t texts[TABLES_MAX][COMMANDS_MAX];
    size_t counts[TABLES_MAX];
    size_t table_count;
} current;

static crux_cli_result_t handler(crux_cli_call_t *call, size_t argc, const char *const *argv,
                                 void *context)
{
    (void)call;
    (void)argc;
    (void)argv;
    (void)context;
    return CRUX_CLI_OK;
}

static void malformed(const char *what)
{
    printf("command_vectors.txt: %s\n", what);
    exit(2);
}

/* Cuts the next field off the line. */
static char *next_field(char **line)
{
    char *start = *line;
    if (start == NULL) {
        malformed("a field is missing");
        return NULL;
    }
    char *tab = strchr(start, '\t');
    *line = NULL;
    if (tab != NULL) {
        *tab = '\0';
        *line = tab + 1;
    }
    return start;
}

static uint8_t next_number(char **line)
{
    const char *text = next_field(line);
    char *end = NULL;
    unsigned long value = strtoul(text, &end, 10);
    if (end == text || *end != '\0' || value > UINT8_MAX) {
        malformed("a number is wrong");
    }
    return (uint8_t)value;
}

/* Decodes a text field into a buffer of TEXT_MAX bytes. NULL for a null pointer. */
static const char *next_text(char **line, char *buffer)
{
    const char *source = next_field(line);
    size_t length = 0;
    if (strcmp(source, "(null)") == 0) {
        return NULL;
    }
    if (strcmp(source, "(empty)") == 0) {
        source = "";
    }
    while (*source != '\0') {
        if (length + 1u >= TEXT_MAX) {
            malformed("a text is too long");
        }
        if (source[0] == '\\' && source[1] == 'x' && source[2] != '\0' && source[3] != '\0') {
            const char digits[] = {source[2], source[3], '\0'};
            buffer[length] = (char)strtoul(digits, NULL, 16);
            source += 4;
        } else {
            buffer[length] = *source;
            source += 1;
        }
        length += 1;
    }
    buffer[length] = '\0';
    return buffer;
}

static void run_case(void)
{
    if (!current.open) {
        return;
    }
    const crux_cli_command_t *tables[TABLES_MAX];
    for (size_t table = 0; table < TABLES_MAX; ++table) {
        tables[table] = current.commands[table];
    }
    const crux_cli_result_t expected = current.accept ? CRUX_CLI_OK : CRUX_CLI_ERR_INVALID_ARGUMENT;
    const size_t expected_table = current.accept ? TABLES_MAX : current.failed;
    size_t failed = TABLES_MAX;
    unsigned before = cli_test_failures;

    cli_test_begin(); /* as the other suites, which also links the scripted access control */
    CHECK(crux_cli_check(tables, current.counts, current.table_count, &failed) == expected);
    CHECK(failed == expected_table);
    CHECK(crux_cli_init(tables, current.counts, current.table_count) == expected);
    CHECK(crux_cli_registry_ready() == current.accept);
    if (cli_test_failures != before) {
        printf("  in the case [%s]\n", current.name);
    }
}

static void begin_case(char *line)
{
    const char *name = next_field(&line);
    const char *verdict = next_field(&line);
    memset(&current, 0, sizeof(current));
    if (strlen(name) >= TEXT_MAX) {
        malformed("a case name is too long");
    }
    memcpy(current.name, name, strlen(name) + 1u);
    current.open = true;
    current.accept = strcmp(verdict, "accept") == 0;
    if (!current.accept) {
        if (strcmp(verdict, "refuse") != 0) {
            malformed("a verdict is neither accept nor refuse");
        }
        current.failed = next_number(&line);
    }
    if (line != NULL) {
        malformed("a case has too many fields");
    }
}

static void add_command(char *line)
{
    size_t table = next_number(&line);
    if (!current.open || table >= TABLES_MAX || current.counts[table] >= COMMANDS_MAX) {
        malformed("a command has no case, or its table is out of range or full");
        return;
    }
    size_t index = current.counts[table];
    crux_cli_command_t *command = &current.commands[table][index];
    texts_t *texts = &current.texts[table][index];
    command->name = next_text(&line, texts->name);
    command->summary = next_text(&line, texts->summary);
    // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
    command->access_class = (crux_cli_access_class_t)next_number(&line);
    command->permission = next_text(&line, texts->permission);
    command->min_args = next_number(&line);
    command->max_args = next_number(&line);
    command->flags = next_number(&line);
    command->handler = next_number(&line) != 0 ? handler : NULL;
    if (line != NULL) {
        malformed("a command has too many fields");
    }
    current.counts[table] += 1;
    if (table >= current.table_count) {
        current.table_count = table + 1u;
    }
}

int main(void)
{
    static char line[LINE_BYTES];
    size_t cases = 0;
    FILE *file = fopen(CLI_COMMAND_VECTORS, "r");
    if (file == NULL) {
        malformed("cannot be opened");
        return 2;
    }
    while (fgets(line, sizeof(line), file) != NULL) {
        size_t length = strcspn(line, "\n");
        if (line[length] != '\n') {
            malformed("a line is too long, or the last line has no end");
        }
        line[length] = '\0';
        if (line[0] == '\0' || line[0] == '#') {
            continue;
        }
        char *rest = line;
        const char *kind = next_field(&rest);
        if (strcmp(kind, "case") == 0) {
            run_case();
            begin_case(rest);
            cases += 1;
        } else if (strcmp(kind, "cmd") == 0) {
            add_command(rest);
        } else {
            malformed("a line is neither a case nor a command");
        }
    }
    (void)fclose(file);
    run_case();
    /* An empty or cut file must not pass. */
    CHECK(cases >= 60);
    return cli_test_finish("cli command vectors");
}
