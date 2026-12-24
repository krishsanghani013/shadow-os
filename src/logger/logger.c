#include <stdio.h>
#include <time.h>

#include "logger.h"

static FILE *log_file;

static const char *level_name(LogLevel level)
{
    switch (level) {
    case LOG_LEVEL_INFO:
        return "INFO";
    case LOG_LEVEL_WARNING:
        return "WARN";
    case LOG_LEVEL_ERROR:
        return "ERROR";
    default:
        return "UNKNOWN";
    }
}

int logger_initialize(const char *path)
{
    if (path == NULL) {
        return 0;
    }

    logger_close();
    log_file = fopen(path, "a");
    if (log_file == NULL) {
        return 0;
    }

    logger_write(LOG_LEVEL_INFO, "Logger initialized");
    return 1;
}

void logger_write(LogLevel level, const char *message)
{
    time_t now;
    struct tm *local_time;
    char timestamp[32];

    if (log_file == NULL || message == NULL) {
        return;
    }

    now = time(NULL);
    local_time = localtime(&now);
    if (local_time == NULL
        || strftime(timestamp, sizeof(timestamp), "%Y-%m-%d %H:%M:%S",
                    local_time) == 0) {
        fputs("ERROR: Could not format log timestamp.\n", stderr);
        return;
    }

    if (fprintf(log_file, "[%s] [%s] %s\n", timestamp, level_name(level),
                message) < 0
        || fflush(log_file) != 0) {
        fputs("ERROR: Failed to write to the system log.\n", stderr);
    }
}

void logger_close(void)
{
    if (log_file != NULL) {
        if (fclose(log_file) != 0) {
            fputs("ERROR: Failed to close the system log.\n", stderr);
        }
        log_file = NULL;
    }
}
