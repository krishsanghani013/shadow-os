#ifndef SHADOW_COMMAND_H
#define SHADOW_COMMAND_H

#include <stddef.h>

#include "config.h"
#include "history.h"
#include "kernel.h"

typedef struct ShellCommandRegistry ShellCommandRegistry;
typedef struct ProcessManager ProcessManager;
typedef struct ProcessLifecycle ProcessLifecycle;
typedef struct Scheduler Scheduler;
typedef struct MemoryManager MemoryManager;
typedef struct VirtualMemoryManager VirtualMemoryManager;
typedef struct VirtualFileSystemManager VirtualFileSystemManager;

typedef struct ShellCommandContext {
    Kernel *kernel;
    ShellHistory *history;
    ShellCommandRegistry *registry;
    ProcessManager *process_manager;
    ProcessLifecycle *process_lifecycle;
    Scheduler *scheduler;
    MemoryManager *memory_manager;
    VirtualMemoryManager *virtual_memory_manager;
    VirtualFileSystemManager *virtual_filesystem_manager;
} ShellCommandContext;

typedef struct {
    char name[SHADOW_COMMAND_NAME_CAPACITY];
    char description[SHADOW_COMMAND_DESCRIPTION_CAPACITY];
    char usage[SHADOW_COMMAND_USAGE_CAPACITY];
    size_t minimum_arguments;
    size_t maximum_arguments;
} ShellCommandInfo;

typedef int (*ShellCommandHandler)(ShellCommandContext *context, int argc,
                                   char *const argv[]);

typedef struct {
    ShellCommandInfo info;
    ShellCommandHandler handler;
} ShellCommandDefinition;

struct ShellCommandRegistry {
    unsigned int initialized;
    size_t count;
    ShellCommandDefinition entries[SHADOW_MAX_REGISTERED_COMMANDS];
};

/* Initialize once before registering commands. Registration copies descriptors. */
void shell_command_registry_initialize(ShellCommandRegistry *registry);
int shell_command_register(ShellCommandRegistry *registry,
                           const ShellCommandDefinition *definition);
int shell_command_register_builtins(ShellCommandRegistry *registry);
size_t shell_command_count(const ShellCommandRegistry *registry);
const ShellCommandInfo *shell_command_at(const ShellCommandRegistry *registry,
                                         size_t index);
const ShellCommandInfo *shell_command_find(
    const ShellCommandRegistry *registry, const char *name);
int shell_command_execute(ShellCommandContext *context, int argc,
                          char *const argv[]);

#endif
