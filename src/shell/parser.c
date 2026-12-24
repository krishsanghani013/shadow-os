#include <ctype.h>
#include <string.h>

#include "parser.h"

ShellParseResult shell_parser_parse(char *input, ShellArguments *parsed)
{
    size_t length = 0;
    char *read_cursor;
    char *write_cursor;

    if (input == NULL || parsed == NULL) {
        return SHELL_PARSE_INVALID_INPUT;
    }

    parsed->argc = 0;
    while (length <= SHADOW_MAX_COMMAND_LENGTH && input[length] != '\0') {
        length++;
    }
    if (length > SHADOW_MAX_COMMAND_LENGTH) {
        return SHELL_PARSE_TOO_LONG;
    }

    read_cursor = input;
    write_cursor = input;
    while (*read_cursor != '\0') {
        int quoted = 0;
        int token_started = 0;
        char *token_start;

        while (isspace((unsigned char)*read_cursor)) {
            read_cursor++;
        }
        if (*read_cursor == '\0') {
            break;
        }
        if (parsed->argc == SHADOW_MAX_ARGUMENTS) {
            return SHELL_PARSE_TOO_MANY_ARGUMENTS;
        }

        token_start = write_cursor;
        parsed->argv[parsed->argc++] = token_start;
        while (*read_cursor != '\0') {
            char current = *read_cursor;

            if (current == '"') {
                quoted = !quoted;
                token_started = 1;
                read_cursor++;
            } else if (!quoted && isspace((unsigned char)current)) {
                break;
            } else {
                *write_cursor++ = current;
                token_started = 1;
                read_cursor++;
            }
        }

        if (quoted) {
            parsed->argc--;
            parsed->argv[parsed->argc] = NULL;
            return SHELL_PARSE_UNMATCHED_QUOTE;
        }

        while (isspace((unsigned char)*read_cursor)) {
            read_cursor++;
        }
        if (!token_started) {
            parsed->argc--;
            return SHELL_PARSE_INVALID_INPUT;
        }
        *write_cursor++ = '\0';
    }

    return parsed->argc == 0 ? SHELL_PARSE_EMPTY : SHELL_PARSE_OK;
}

const char *shell_parser_error(ShellParseResult result)
{
    switch (result) {
    case SHELL_PARSE_OK:
    case SHELL_PARSE_EMPTY:
        return "no parsing error";
    case SHELL_PARSE_INVALID_INPUT:
        return "invalid parser input";
    case SHELL_PARSE_TOO_LONG:
        return "command exceeds the maximum length";
    case SHELL_PARSE_TOO_MANY_ARGUMENTS:
        return "command exceeds the maximum argument count";
    case SHELL_PARSE_UNMATCHED_QUOTE:
        return "unmatched double quote";
    default:
        return "unknown parser error";
    }
}
