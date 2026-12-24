#include <stdio.h>
#include <string.h>

#include "history.h"

int main(void)
{
    ShellHistory history;
    char oversized[SHADOW_INPUT_CAPACITY + 1];
    size_t index;

    shell_history_initialize(&history);
    if (!shell_history_add(&history, " \t\r\n ")
        || shell_history_count(&history) != 0
        || !shell_history_add(&history, "  version \t")
        || strcmp(shell_history_get(&history, 0), "  version \t") != 0
        || !shell_history_add(&history, "\tversion ")
        || shell_history_count(&history) != 1
        || strcmp(shell_history_get(&history, 0), "  version \t") != 0) {
        fputs("History whitespace or duplicate test failed.\n", stderr);
        return 1;
    }

    shell_history_clear(&history);
    if (!shell_history_add(&history, "  echo  hello ")
        || !shell_history_add(&history, "echo  hello\t")
        || shell_history_count(&history) != 1
        || strcmp(shell_history_get(&history, 0), "  echo  hello ") != 0
        || !shell_history_add(&history, "echo hello")
        || shell_history_count(&history) != 2
        || strcmp(shell_history_get(&history, 1), "echo hello") != 0) {
        fputs("History whitespace normalization test failed.\n", stderr);
        return 1;
    }

    shell_history_clear(&history);
    if (!shell_history_add(&history, "version")
        || !shell_history_add(&history, "version")
        || shell_history_count(&history) != 1
        || strcmp(shell_history_get(&history, 0), "version") != 0) {
        fputs("History exact duplicate test failed.\n", stderr);
        return 1;
    }

    for (index = 1; index < SHADOW_HISTORY_CAPACITY + 4; index++) {
        char entry[32];
        (void)snprintf(entry, sizeof(entry), "command-%u", (unsigned)index);
        if (!shell_history_add(&history, entry)) {
            fputs("History rejected a valid entry.\n", stderr);
            return 1;
        }
    }
    if (shell_history_count(&history) != SHADOW_HISTORY_CAPACITY
        || strcmp(shell_history_get(&history, 0), "command-4") != 0
        || strcmp(shell_history_get(&history, SHADOW_HISTORY_CAPACITY - 1),
                   "command-35") != 0
        || shell_history_get(&history, SHADOW_HISTORY_CAPACITY) != NULL) {
        fputs("History capacity and overflow test failed.\n", stderr);
        return 1;
    }

    memset(oversized, 'x', sizeof(oversized) - 1);
    oversized[sizeof(oversized) - 1] = '\0';
    if (shell_history_add(&history, oversized)) {
        fputs("History accepted an oversized entry.\n", stderr);
        return 1;
    }
    shell_history_clear(&history);
    if (shell_history_count(&history) != 0
        || shell_history_get(&history, 0) != NULL) {
        fputs("History clear test failed.\n", stderr);
        return 1;
    }

    puts("Shell history tests passed.");
    return 0;
}
