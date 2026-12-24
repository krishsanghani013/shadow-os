#include <ctype.h>
#include <string.h>

#include "history.h"

static int entries_match_ignoring_outer_whitespace(const char *left,
                                                   size_t left_length,
                                                   const char *right,
                                                   size_t right_length)
{
    size_t left_start = 0;
    size_t right_start = 0;

    while (left_start < left_length
           && isspace((unsigned char)left[left_start])) {
        left_start++;
    }
    while (right_start < right_length
           && isspace((unsigned char)right[right_start])) {
        right_start++;
    }
    while (left_length > left_start
           && isspace((unsigned char)left[left_length - 1])) {
        left_length--;
    }
    while (right_length > right_start
           && isspace((unsigned char)right[right_length - 1])) {
        right_length--;
    }

    return left_length - left_start == right_length - right_start
        && memcmp(left + left_start, right + right_start,
                  left_length - left_start) == 0;
}

void shell_history_initialize(ShellHistory *history)
{
    if (history != NULL) {
        memset(history, 0, sizeof(*history));
    }
}

int shell_history_add(ShellHistory *history, const char *entry)
{
    size_t length = 0;
    size_t index;
    int has_non_whitespace = 0;

    if (history == NULL || entry == NULL
        || history->count > SHADOW_HISTORY_CAPACITY) {
        return 0;
    }

    while (length < SHADOW_INPUT_CAPACITY && entry[length] != '\0') {
        length++;
    }
    if (length == SHADOW_INPUT_CAPACITY) {
        return 0;
    }

    for (index = 0; index < length; index++) {
        if (!isspace((unsigned char)entry[index])) {
            has_non_whitespace = 1;
            break;
        }
    }
    if (!has_non_whitespace) {
        return 1;
    }

    if (history->count > 0) {
        const char *previous = history->entries[history->count - 1];
        size_t previous_length = strlen(previous);

        if (entries_match_ignoring_outer_whitespace(
                previous, previous_length, entry, length)) {
            return 1;
        }
    }

    if (history->count == SHADOW_HISTORY_CAPACITY) {
        memmove(history->entries, history->entries + 1,
                (SHADOW_HISTORY_CAPACITY - 1) * sizeof(history->entries[0]));
        history->count--;
    }

    memcpy(history->entries[history->count], entry, length + 1);
    history->count++;
    return 1;
}

void shell_history_clear(ShellHistory *history)
{
    if (history != NULL) {
        memset(history, 0, sizeof(*history));
    }
}

size_t shell_history_count(const ShellHistory *history)
{
    if (history == NULL || history->count > SHADOW_HISTORY_CAPACITY) {
        return 0;
    }
    return history->count;
}

const char *shell_history_get(const ShellHistory *history, size_t index)
{
    if (history == NULL || history->count > SHADOW_HISTORY_CAPACITY
        || index >= history->count) {
        return NULL;
    }
    return history->entries[index];
}
