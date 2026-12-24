#ifndef SHADOW_HISTORY_H
#define SHADOW_HISTORY_H

#include <stddef.h>

#include "config.h"

typedef struct {
    size_t count;
    char entries[SHADOW_HISTORY_CAPACITY][SHADOW_INPUT_CAPACITY];
} ShellHistory;

void shell_history_initialize(ShellHistory *history);
int shell_history_add(ShellHistory *history, const char *entry);
void shell_history_clear(ShellHistory *history);
size_t shell_history_count(const ShellHistory *history);
const char *shell_history_get(const ShellHistory *history, size_t index);

#endif
