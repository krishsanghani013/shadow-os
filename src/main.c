#include <stdio.h>

#include "kernel.h"
#include "memory_commands.h"
#include "process_commands.h"
#include "scheduler_commands.h"
#include "shell.h"
#include "virtual_memory_commands.h"
#include "virtual_filesystem_commands.h"

static int register_subsystem_commands(ShellCommandRegistry *registry)
{
    return process_commands_register(registry)
        && scheduler_commands_register(registry)
        && memory_commands_register(registry)
        && virtual_memory_commands_register(registry)
        && virtual_filesystem_commands_register(registry);
}

int main(void)
{
    Kernel kernel;

    if (!kernel_initialize(&kernel)) {
        return 1;
    }

    shell_run_with_registration(&kernel, register_subsystem_commands);
    return 0;
}
