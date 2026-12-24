#ifndef SHADOW_LOGGER_H
#define SHADOW_LOGGER_H

typedef enum {
    LOG_LEVEL_INFO = 0,
    LOG_LEVEL_WARNING,
    LOG_LEVEL_ERROR
} LogLevel;

int logger_initialize(const char *path);
void logger_write(LogLevel level, const char *message);
void logger_close(void);

#endif
