#include <stdio.h>
#include <string.h>

#include "parser.h"

static int parse_case(const char *source, ShellParseResult expected_result,
                      size_t expected_argc, const char *const expected_argv[])
{
    char input[SHADOW_INPUT_CAPACITY];
    ShellArguments parsed;
    size_t index;

    if (strlen(source) >= sizeof(input)) {
        return 0;
    }
    memcpy(input, source, strlen(source) + 1);
    if (shell_parser_parse(input, &parsed) != expected_result
        || parsed.argc != expected_argc) {
        return 0;
    }
    if (expected_argv != NULL) {
        for (index = 0; index < expected_argc; index++) {
            if (strcmp(parsed.argv[index], expected_argv[index]) != 0) {
                return 0;
            }
        }
    }
    return 1;
}

int main(void)
{
    static const char *const single[] = {"help"};
    static const char *const multiple[] = {"echo", "hello", "world"};
    static const char *const quoted[] = {"echo", "hello world"};
    static const char *const quoted_empty[] = {"echo", ""};
    static const char *const mixed[] = {"echo", "before middle after"};
    char full_length[SHADOW_INPUT_CAPACITY + 1];
    char too_many[SHADOW_INPUT_CAPACITY];
    ShellArguments parsed;
    size_t index;
    size_t position;

    if (!parse_case("", SHELL_PARSE_EMPTY, 0, NULL)
        || !parse_case(" \t  ", SHELL_PARSE_EMPTY, 0, NULL)
        || !parse_case("  help   ", SHELL_PARSE_OK, 1, single)
        || !parse_case("echo hello   world", SHELL_PARSE_OK, 3, multiple)
        || !parse_case("echo \"hello world\"", SHELL_PARSE_OK, 2, quoted)
        || !parse_case("echo \"\"", SHELL_PARSE_OK, 2, quoted_empty)
        || !parse_case("echo before\" middle \"after", SHELL_PARSE_OK, 2,
                       mixed)
        || !parse_case("echo \"unmatched", SHELL_PARSE_UNMATCHED_QUOTE, 1,
                       NULL)
        || shell_parser_parse(NULL, &parsed) != SHELL_PARSE_INVALID_INPUT
        || shell_parser_parse("help", NULL) != SHELL_PARSE_INVALID_INPUT) {
        fputs("Shell parser test failed for basic or invalid input.\n", stderr);
        return 1;
    }

    for (index = 0; index < SHADOW_MAX_ARGUMENTS; index++) {
        if (index > 0) {
            full_length[index * 2 - 1] = ' ';
        }
        full_length[index * 2] = 'a';
    }
    full_length[SHADOW_MAX_ARGUMENTS * 2 - 1] = '\0';
    if (!parse_case(full_length, SHELL_PARSE_OK, SHADOW_MAX_ARGUMENTS,
                    NULL)) {
        fputs("Shell parser failed at the maximum argument count.\n", stderr);
        return 1;
    }

    position = 0;
    for (index = 0; index < SHADOW_MAX_ARGUMENTS + 1; index++) {
        if (index > 0) {
            too_many[position++] = ' ';
        }
        too_many[position++] = 'a';
    }
    too_many[position] = '\0';
    if (shell_parser_parse(too_many, &parsed)
        != SHELL_PARSE_TOO_MANY_ARGUMENTS) {
        fputs("Shell parser did not reject too many arguments.\n", stderr);
        return 1;
    }

    memset(full_length, 'x', SHADOW_MAX_COMMAND_LENGTH);
    full_length[SHADOW_MAX_COMMAND_LENGTH] = '\0';
    full_length[sizeof(full_length) - 1] = '\0';
    if (shell_parser_parse(full_length, &parsed) != SHELL_PARSE_OK) {
        fputs("Shell parser rejected a command at the length limit.\n", stderr);
        return 1;
    }
    full_length[SHADOW_MAX_COMMAND_LENGTH] = 'x';
    full_length[SHADOW_MAX_COMMAND_LENGTH + 1] = '\0';
    if (shell_parser_parse(full_length, &parsed) != SHELL_PARSE_TOO_LONG) {
        fputs("Shell parser did not reject an overlong command.\n", stderr);
        return 1;
    }

    puts("Shell parser tests passed.");
    return 0;
}
