#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <windows.h>
#endif

#include "command.h"
#include "config.h"
#include "logger.h"

static int command_help(ShellCommandContext *context, int argc,
                        char *const argv[]);
static int command_clear(ShellCommandContext *context, int argc,
                         char *const argv[]);
static int command_version(ShellCommandContext *context, int argc,
                           char *const argv[]);
static int command_sysinfo(ShellCommandContext *context, int argc,
                           char *const argv[]);
static int command_shutdown(ShellCommandContext *context, int argc,
                            char *const argv[]);
static int command_restart(ShellCommandContext *context, int argc,
                           char *const argv[]);
static int command_echo(ShellCommandContext *context, int argc,
                        char *const argv[]);
static int command_whoami(ShellCommandContext *context, int argc,
                          char *const argv[]);
static int command_date(ShellCommandContext *context, int argc,
                        char *const argv[]);
static int command_uptime(ShellCommandContext *context, int argc,
                          char *const argv[]);
static int command_history(ShellCommandContext *context, int argc,
                           char *const argv[]);

#define COMMAND(name_value, description_value, usage_value, minimum_value, maximum_value, handler_value) \
    {{{name_value}, {description_value}, {usage_value}, minimum_value, maximum_value}, handler_value}

static const ShellCommandDefinition builtin_commands[] = {
    COMMAND("help", "List commands or show command help", "help [command]",
            0, 1, command_help),
    COMMAND("clear", "Clear the terminal screen", "clear", 0, 0,
            command_clear),
    COMMAND("version", "Display the SHADOW OS version", "version", 0, 0,
            command_version),
    COMMAND("sysinfo", "Display simulated system information", "sysinfo", 0, 0,
            command_sysinfo),
    COMMAND("shutdown", "Stop the simulated operating system", "shutdown",
            0, 0, command_shutdown),
    COMMAND("restart", "Restart the simulated operating system", "restart",
            0, 0, command_restart),
    COMMAND("echo", "Print the supplied text", "echo <text>", 1,
            SHADOW_MAX_ARGUMENTS - 1, command_echo),
    COMMAND("whoami", "Display the simulated user identity", "whoami", 0, 0,
            command_whoami),
    COMMAND("date", "Display the local system date and time", "date", 0, 0,
            command_date),
    COMMAND("uptime", "Display simulator uptime", "uptime", 0, 0,
            command_uptime),
    COMMAND("history", "Display or clear command history",
            "history [clear]", 0, 1, command_history)
};

#undef COMMAND

static int has_terminator(const char *text, size_t capacity)
{
    return memchr(text, '\0', capacity) != NULL;
}

static int has_non_whitespace(const char *text)
{
    while (*text != '\0') {
        if (!isspace((unsigned char)*text)) {
            return 1;
        }
        text++;
    }
    return 0;
}

static int valid_command_name(const char *name)
{
    size_t index;

    if (name[0] == '\0' || !isalpha((unsigned char)name[0])) {
        return 0;
    }

    for (index = 1; name[index] != '\0'; index++) {
        unsigned char character = (unsigned char)name[index];
        if (!isalnum(character) && character != '-' && character != '_') {
            return 0;
        }
    }
    return 1;
}

void shell_command_registry_initialize(ShellCommandRegistry *registry)
{
    if (registry != NULL) {
        memset(registry, 0, sizeof(*registry));
        registry->initialized = 1;
    }
}

static const ShellCommandDefinition *find_registered_command(
    const ShellCommandRegistry *registry, const char *name)
{
    size_t index;

    if (registry == NULL || registry->initialized != 1 || name == NULL
        || registry->count > SHADOW_MAX_REGISTERED_COMMANDS) {
        return NULL;
    }
    for (index = 0; index < registry->count; index++) {
        if (strcmp(name, registry->entries[index].info.name) == 0) {
            return &registry->entries[index];
        }
    }
    return NULL;
}

int shell_command_register(ShellCommandRegistry *registry,
                           const ShellCommandDefinition *definition)
{
    ShellCommandDefinition *entry;
    const ShellCommandInfo *info;

    if (registry == NULL || registry->initialized != 1 || definition == NULL
        || registry->count > SHADOW_MAX_REGISTERED_COMMANDS) {
        return 0;
    }

    info = &definition->info;
    if (!has_terminator(info->name, sizeof(info->name))
        || !has_terminator(info->description, sizeof(info->description))
        || !has_terminator(info->usage, sizeof(info->usage))
        || !valid_command_name(info->name)
        || !has_non_whitespace(info->description)
        || !has_non_whitespace(info->usage) || definition->handler == NULL
        || info->minimum_arguments > info->maximum_arguments
        || info->maximum_arguments > SHADOW_MAX_ARGUMENTS - 1
        || registry->count == SHADOW_MAX_REGISTERED_COMMANDS
        || find_registered_command(registry, info->name) != NULL) {
        return 0;
    }

    entry = &registry->entries[registry->count++];
    *entry = *definition;
    return 1;
}

int shell_command_register_builtins(ShellCommandRegistry *registry)
{
    size_t index;

    if (registry == NULL) {
        return 0;
    }
    for (index = 0;
         index < sizeof(builtin_commands) / sizeof(builtin_commands[0]);
         index++) {
        if (!shell_command_register(registry, &builtin_commands[index])) {
            return 0;
        }
    }
    return 1;
}

static void print_usage(const ShellCommandInfo *command)
{
    printf("Error: usage: %s\n", command->usage);
}

size_t shell_command_count(const ShellCommandRegistry *registry)
{
    if (registry == NULL || registry->initialized != 1
        || registry->count > SHADOW_MAX_REGISTERED_COMMANDS) {
        return 0;
    }
    return registry->count;
}

const ShellCommandInfo *shell_command_at(const ShellCommandRegistry *registry,
                                         size_t index)
{
    if (registry == NULL || registry->initialized != 1
        || registry->count > SHADOW_MAX_REGISTERED_COMMANDS
        || index >= registry->count) {
        return NULL;
    }
    return &registry->entries[index].info;
}

const ShellCommandInfo *shell_command_find(const ShellCommandRegistry *registry,
                                           const char *name)
{
    const ShellCommandDefinition *command =
        find_registered_command(registry, name);
    return command == NULL ? NULL : &command->info;
}

int shell_command_execute(ShellCommandContext *context, int argc,
                          char *const argv[])
{
    const ShellCommandDefinition *command;
    size_t argument_count;

    if (context == NULL || context->kernel == NULL || context->history == NULL
        || context->registry == NULL || argc < 1 || argv == NULL
        || argv[0] == NULL) {
        fputs("Error: command execution context is invalid.\n", stderr);
        return 0;
    }

    command = find_registered_command(context->registry, argv[0]);
    if (command == NULL) {
        printf("Error: unknown command '%s'. Type 'help' to list commands.\n",
               argv[0]);
        logger_write(LOG_LEVEL_WARNING, "Unknown shell command entered");
        return 0;
    }

    argument_count = (size_t)(argc - 1);
    if (argument_count < command->info.minimum_arguments
        || argument_count > command->info.maximum_arguments) {
        print_usage(&command->info);
        logger_write(LOG_LEVEL_WARNING, "Invalid arguments for shell command");
        return 0;
    }

    {
        char log_message[96];
        (void)snprintf(log_message, sizeof(log_message),
                       "Shell command executed: %s", command->info.name);
        logger_write(LOG_LEVEL_INFO, log_message);
    }
    return command->handler(context, argc, argv);
}

static int command_help(ShellCommandContext *context, int argc,
                        char *const argv[])
{
    const ShellCommandInfo *target;
    size_t index;

    if (argc == 2) {
        target = shell_command_find(context->registry, argv[1]);
        if (target == NULL) {
            printf("Error: no help available for command '%s'.\n", argv[1]);
            logger_write(LOG_LEVEL_WARNING, "Unknown help target requested");
            return 0;
        }
        printf("%s - %s\nUsage: %s\n", target->name, target->description,
               target->usage);
        return 1;
    }

    puts("Available commands:");
    puts("  COMMAND    USAGE                 DESCRIPTION");
    puts("  ---------- --------------------- --------------------------------");
    for (index = 0; index < shell_command_count(context->registry); index++) {
        const ShellCommandInfo *entry =
            shell_command_at(context->registry, index);
        printf("  %-10s %-21s %s\n", entry->name, entry->usage,
               entry->description);
    }
    puts("Use 'help <command>' for details about a command.");
    return 1;
}

static int command_clear(ShellCommandContext *context, int argc,
                         char *const argv[])
{
    (void)context;
    (void)argc;
    (void)argv;

#ifdef _WIN32
    {
        HANDLE console = GetStdHandle(STD_OUTPUT_HANDLE);
        CONSOLE_SCREEN_BUFFER_INFO info;
        DWORD cells;
        DWORD written;
        COORD home = {0, 0};

        if (console == INVALID_HANDLE_VALUE || console == NULL
            || !GetConsoleScreenBufferInfo(console, &info)) {
            puts("\n\n\n\n\n");
            return 1;
        }

        cells = (DWORD)(info.dwSize.X * info.dwSize.Y);
        if (!FillConsoleOutputCharacterA(console, ' ', cells, home, &written)
            || !FillConsoleOutputAttribute(console, info.wAttributes, cells,
                                           home, &written)
            || !SetConsoleCursorPosition(console, home)) {
            fputs("Error: unable to clear the console screen.\n", stderr);
            return 0;
        }
    }
#else
    puts("\n\n\n\n\n");
#endif
    return 1;
}

static int command_version(ShellCommandContext *context, int argc,
                           char *const argv[])
{
    (void)context;
    (void)argc;
    (void)argv;
    printf("%s version %s\n", SHADOW_OS_NAME, SHADOW_OS_VERSION);
    return 1;
}

static int command_sysinfo(ShellCommandContext *context, int argc,
                           char *const argv[])
{
    (void)argc;
    (void)argv;
    printf("%s v%s\n", SHADOW_OS_NAME, SHADOW_OS_VERSION);
    puts("Platform: Windows-hosted C11 simulation");
    printf("Kernel state: %s\n", kernel_state_name(context->kernel->state));
    printf("Uptime: %llu seconds\n",
           (unsigned long long)(kernel_uptime_ms(context->kernel)
                                / UINT64_C(1000)));
    puts("Hardware metrics: simulated; host hardware is not controlled.");
    return 1;
}

static int command_shutdown(ShellCommandContext *context, int argc,
                            char *const argv[])
{
    (void)argc;
    (void)argv;
    logger_write(LOG_LEVEL_INFO, "Shell shutdown requested");
    context->virtual_filesystem_manager = NULL;
    kernel_shutdown(context->kernel);
    return 1;
}

static int command_restart(ShellCommandContext *context, int argc,
                           char *const argv[])
{
    (void)argc;
    (void)argv;
    context->virtual_filesystem_manager = NULL;
    if (!kernel_restart(context->kernel)) {
        fputs("Error: system restart failed.\n", stderr);
        return 0;
    }
    context->virtual_filesystem_manager =
        context->kernel->virtual_filesystem_manager;
    puts("System restarted successfully.");
    return 1;
}

static int command_echo(ShellCommandContext *context, int argc,
                        char *const argv[])
{
    int index;
    (void)context;

    for (index = 1; index < argc; index++) {
        if (index > 1) {
            putchar(' ');
        }
        fputs(argv[index], stdout);
    }
    putchar('\n');
    return 1;
}

static int command_whoami(ShellCommandContext *context, int argc,
                          char *const argv[])
{
    (void)context;
    (void)argc;
    (void)argv;
    puts("root (simulated SHADOW OS user; not a Windows account)");
    return 1;
}

static int command_date(ShellCommandContext *context, int argc,
                        char *const argv[])
{
    time_t now;
    struct tm *local_time;
    char formatted[32];
    (void)context;
    (void)argc;
    (void)argv;

    now = time(NULL);
    local_time = localtime(&now);
    if (local_time == NULL
        || strftime(formatted, sizeof(formatted), "%Y-%m-%d %H:%M:%S",
                    local_time) == 0) {
        fputs("Error: unable to read the local system date and time.\n", stderr);
        return 0;
    }
    printf("Local system date and time: %s\n", formatted);
    return 1;
}

static int command_uptime(ShellCommandContext *context, int argc,
                          char *const argv[])
{
    (void)argc;
    (void)argv;
    printf("Simulator uptime: %llu seconds\n",
           (unsigned long long)(kernel_uptime_ms(context->kernel)
                                / UINT64_C(1000)));
    return 1;
}

static int command_history(ShellCommandContext *context, int argc,
                           char *const argv[])
{
    size_t index;

    if (argc == 2) {
        if (strcmp(argv[1], "clear") != 0) {
            fputs("Error: usage: history [clear]\n", stderr);
            logger_write(LOG_LEVEL_WARNING, "Invalid history subcommand");
            return 0;
        }
        shell_history_clear(context->history);
        puts("Command history cleared.");
        logger_write(LOG_LEVEL_INFO, "Command history cleared");
        return 1;
    }

    if (shell_history_count(context->history) == 0) {
        puts("No commands in history.");
        return 1;
    }
    puts("Command history:");
    for (index = 0; index < shell_history_count(context->history); index++) {
        printf("  %3u  %s\n", (unsigned)(index + 1),
               shell_history_get(context->history, index));
    }
    return 1;
}
