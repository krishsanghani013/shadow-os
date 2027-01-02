#ifndef SHADOW_KERNEL_H
#define SHADOW_KERNEL_H

#include <stdint.h>

#include "memory_manager.h"
#include "process_manager.h"
#include "process_lifecycle.h"
#include "virtual_memory.h"
#include "virtual_filesystem.h"

typedef enum {
    KERNEL_STATE_OFF = 0,
    KERNEL_STATE_INITIALIZING,
    KERNEL_STATE_RUNNING,
    KERNEL_STATE_SHUTTING_DOWN,
    KERNEL_STATE_FAILED
} KernelState;

typedef struct {
    KernelState state;
    uint64_t boot_time_ms;
    ProcessManager process_manager;
    MemoryManager memory_manager;
    VirtualMemoryManager virtual_memory_manager;
    VirtualFileSystemManager *virtual_filesystem_manager;
    ProcessLifecycle process_lifecycle;
} Kernel;

int kernel_initialize(Kernel *kernel);
void kernel_shutdown(Kernel *kernel);
int kernel_restart(Kernel *kernel);
uint64_t kernel_uptime_ms(const Kernel *kernel);
const char *kernel_state_name(KernelState state);

#endif
