#include <stdio.h>
#include <string.h>

#include "command.h"

static size_t handler_calls;

static int test_handler(ShellCommandContext *context, int argc,
                        char *const argv[])
{
    (void)context;
    if (argc != 2 || strcmp(argv[1], "value") != 0) {
        return 0;
    }
    handler_calls++;
    return 1;
}

int main(void)
{
    Kernel kernel = {0};
    ShellHistory history;
    ShellCommandRegistry registry;
    ShellCommandContext context;
    ShellCommandDefinition definition = {
        {
            "probe",
            "Test extension command",
            "probe <value>",
            1,
            1
        },
        test_handler
    };
    ShellCommandDefinition invalid;
    ShellCommandRegistry uninitialized;
    char *valid_arguments[] = {"probe", "value"};
    char *invalid_arguments[] = {"probe"};
    char *unknown_arguments[] = {"not-registered"};
    unsigned int suffix = 0;

    memset(&uninitialized, 0xA5, sizeof(uninitialized));
    if (shell_command_register(&uninitialized, &definition)
        || shell_command_count(&uninitialized) != 0) {
        fputs("Command registry accepted an uninitialized registry.\n", stderr);
        return 1;
    }

    shell_history_initialize(&history);
    kernel.state = KERNEL_STATE_RUNNING;
    shell_command_registry_initialize(&registry);
    context.kernel = &kernel;
    context.history = &history;
    context.registry = &registry;

    if (shell_command_count(&registry) != 0
        || !shell_command_register_builtins(&registry)
        || shell_command_find(&registry, "echo") == NULL
        || !shell_command_register(&registry, &definition)) {
        fputs("Command registry initialization failed.\n", stderr);
        return 1;
    }

    definition.info.name[0] = 'x';
    if (shell_command_find(&registry, "probe") == NULL
        || !shell_command_execute(&context, 2, valid_arguments)
        || handler_calls != 1
        || shell_command_execute(&context, 1, invalid_arguments)
        || shell_command_execute(&context, 1, unknown_arguments)
        || handler_calls != 1
        || shell_command_at(&registry, shell_command_count(&registry)) != NULL) {
        fputs("Command dispatch or descriptor-copy test failed.\n", stderr);
        return 1;
    }

    invalid = definition;
    memcpy(invalid.info.name, "probe", sizeof("probe"));
    if (shell_command_register(&registry, &invalid)) {
        fputs("Command registry accepted a duplicate name.\n", stderr);
        return 1;
    }

    invalid = definition;
    memcpy(invalid.info.name, "bad name", sizeof("bad name"));
    if (shell_command_register(&registry, &invalid)) {
        fputs("Command registry accepted an invalid name.\n", stderr);
        return 1;
    }

    invalid = definition;
    invalid.info.maximum_arguments = SHADOW_MAX_ARGUMENTS;
    if (shell_command_register(&registry, &invalid)) {
        fputs("Command registry accepted an unsupported argument limit.\n",
              stderr);
        return 1;
    }

    invalid = definition;
    invalid.info.minimum_arguments = 2;
    if (shell_command_register(&registry, &invalid)) {
        fputs("Command registry accepted an inverted argument range.\n",
              stderr);
        return 1;
    }

    invalid = definition;
    invalid.handler = NULL;
    if (shell_command_register(&registry, &invalid)) {
        fputs("Command registry accepted a missing handler.\n", stderr);
        return 1;
    }

    invalid = definition;
    memset(invalid.info.description, ' ', sizeof(invalid.info.description));
    invalid.info.description[sizeof(invalid.info.description) - 1] = '\0';
    if (shell_command_register(&registry, &invalid)) {
        fputs("Command registry accepted blank description metadata.\n",
              stderr);
        return 1;
    }

    invalid = definition;
    memset(invalid.info.usage, '\t', sizeof(invalid.info.usage));
    invalid.info.usage[sizeof(invalid.info.usage) - 1] = '\0';
    if (shell_command_register(&registry, &invalid)) {
        fputs("Command registry accepted blank usage metadata.\n", stderr);
        return 1;
    }

    invalid = definition;
    memset(invalid.info.name, 'x', sizeof(invalid.info.name));
    if (shell_command_register(&registry, &invalid)) {
        fputs("Command registry accepted a non-terminated name.\n", stderr);
        return 1;
    }

    while (shell_command_count(&registry) < SHADOW_MAX_REGISTERED_COMMANDS) {
        char name[SHADOW_COMMAND_NAME_CAPACITY];

        (void)snprintf(name, sizeof(name), "module%u", suffix++);
        memset(&invalid, 0, sizeof(invalid));
        (void)snprintf(invalid.info.name, sizeof(invalid.info.name), "%s",
                       name);
        (void)snprintf(invalid.info.description,
                       sizeof(invalid.info.description), "Extension test");
        (void)snprintf(invalid.info.usage, sizeof(invalid.info.usage), "%s",
                       name);
        invalid.handler = test_handler;
        if (!shell_command_register(&registry, &invalid)) {
            fputs("Command registry rejected an entry below its capacity.\n",
                  stderr);
            return 1;
        }
    }
    if (shell_command_register(&registry, &invalid)
        || shell_command_count(&registry) != SHADOW_MAX_REGISTERED_COMMANDS) {
        fputs("Command registry did not enforce its capacity.\n", stderr);
        return 1;
    }

    puts("Shell command registry tests passed.");
    return 0;
}
