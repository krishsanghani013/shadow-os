#ifndef SHADOW_SHELL_H
#define SHADOW_SHELL_H

#include "command.h"
#include "kernel.h"

typedef int (*ShellCommandRegistrationHook)(ShellCommandRegistry *registry);

void shell_run(Kernel *kernel);
void shell_run_with_registration(Kernel *kernel,
                                 ShellCommandRegistrationHook registration_hook);

#endif
