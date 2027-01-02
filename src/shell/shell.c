#include <stdio.h>
#include <string.h>

#include "command.h"
#include "config.h"
#include "history.h"
#include "logger.h"
#include "parser.h"
#include "scheduler.h"
#include "shell.h"

static void print_prompt(void)
{
    fputs("root@shadow:~$ ", stdout);
    fflush(stdout);
}

static int is_history_command(const ShellArguments *arguments)
{
    return arguments->argc > 0 && strcmp(arguments->argv[0], "history") == 0;
}

static void discard_overlong_line(void)
{
    int character;

    while ((character = getchar()) != '\n' && character != EOF) {
    }
}

void shell_run_with_registration(
    Kernel *kernel, ShellCommandRegistrationHook registration_hook)
{
    char input[SHADOW_INPUT_CAPACITY];
    char history_entry[SHADOW_INPUT_CAPACITY];
    ShellHistory history;
    ShellCommandRegistry registry;
    ShellCommandContext context;
    Scheduler scheduler;
    int registration_succeeded;

    if (kernel == NULL) {
        fputs("Error: shell cannot start without a kernel instance.\n", stderr);
        return;
    }

    shell_history_initialize(&history);
    scheduler_initialize(&scheduler);
    shell_command_registry_initialize(&registry);
    registration_succeeded = shell_command_register_builtins(&registry);
    if (registration_succeeded && registration_hook != NULL) {
        registration_succeeded = registration_hook(&registry);
    }
    if (!registration_succeeded) {
        fputs("Error: failed to register shell commands.\n", stderr);
        logger_write(LOG_LEVEL_ERROR, "Shell command registration failed");
        scheduler_destroy(&scheduler);
        kernel_shutdown(kernel);
        return;
    }
    context.kernel = kernel;
    context.history = &history;
    context.registry = &registry;
    context.process_manager = &kernel->process_manager;
    context.process_lifecycle = &kernel->process_lifecycle;
    context.scheduler = &scheduler;
    context.memory_manager = &kernel->memory_manager;
    context.virtual_memory_manager = &kernel->virtual_memory_manager;
    context.virtual_filesystem_manager =
        kernel->virtual_filesystem_manager;
    logger_write(LOG_LEVEL_INFO, "Shell started");
    puts("Type 'help' for available commands.");

    while (kernel->state == KERNEL_STATE_RUNNING) {
        ShellArguments parsed;
        ShellParseResult result;
        size_t length;

        print_prompt();
        if (fgets(input, sizeof(input), stdin) == NULL) {
            if (ferror(stdin)) {
                fputs("\nError: input read failed; shutting down.\n", stderr);
                logger_write(LOG_LEVEL_ERROR, "Shell input read failed");
            } else {
                logger_write(LOG_LEVEL_INFO, "Shell shutdown: input ended");
            }
            kernel_shutdown(kernel);
            context.virtual_filesystem_manager = NULL;
            break;
        }

        length = strlen(input);
        if (length > 0 && input[length - 1] == '\n') {
            input[--length] = '\0';
            if (length > 0 && input[length - 1] == '\r') {
                input[--length] = '\0';
            }
        } else if (!feof(stdin) && length == sizeof(input) - 1) {
            int next_character = getchar();

            if (next_character != '\n' && next_character != EOF) {
                discard_overlong_line();
                fputs("Error: command exceeds the maximum length; ignored.\n",
                      stderr);
                logger_write(LOG_LEVEL_WARNING, "Overlong shell input rejected");
                continue;
            }
        }

        memcpy(history_entry, input, length + 1);
        result = shell_parser_parse(input, &parsed);
        if (result == SHELL_PARSE_EMPTY) {
            continue;
        }
        if (result != SHELL_PARSE_OK) {
            printf("Error: %s.\n", shell_parser_error(result));
            logger_write(LOG_LEVEL_WARNING, "Shell parser rejected input");
            continue;
        }

        if (!is_history_command(&parsed)
            && !shell_history_add(&history, history_entry)) {
            fputs("Error: command history could not store this input.\n",
                  stderr);
            logger_write(LOG_LEVEL_ERROR, "Shell history storage failed");
            continue;
        }
        context.virtual_filesystem_manager =
            kernel->virtual_filesystem_manager;
        (void)shell_command_execute(&context, (int)parsed.argc, parsed.argv);
        context.virtual_filesystem_manager =
            kernel->virtual_filesystem_manager;
    }
    scheduler_destroy(&scheduler);
}

void shell_run(Kernel *kernel)
{
    shell_run_with_registration(kernel, NULL);
}
