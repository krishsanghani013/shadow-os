#ifndef SHADOW_PARSER_H
#define SHADOW_PARSER_H

#include <stddef.h>

#include "config.h"

typedef enum {
    SHELL_PARSE_OK = 0,
    SHELL_PARSE_EMPTY,
    SHELL_PARSE_INVALID_INPUT,
    SHELL_PARSE_TOO_LONG,
    SHELL_PARSE_TOO_MANY_ARGUMENTS,
    SHELL_PARSE_UNMATCHED_QUOTE
} ShellParseResult;

typedef struct {
    size_t argc;
    char *argv[SHADOW_MAX_ARGUMENTS];
} ShellArguments;

/*
 * Token pointers refer to and modify the supplied writable input buffer.
 * The buffer must have at least SHADOW_INPUT_CAPACITY bytes.
 */
ShellParseResult shell_parser_parse(char *input, ShellArguments *parsed);
const char *shell_parser_error(ShellParseResult result);

#endif
