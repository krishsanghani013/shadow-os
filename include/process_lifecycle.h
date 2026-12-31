#ifndef SHADOW_PROCESS_LIFECYCLE_H
#define SHADOW_PROCESS_LIFECYCLE_H

#include <stdint.h>

#include "memory_manager.h"
#include "process_manager.h"
#include "virtual_memory.h"

typedef struct ProcessLifecycle {
    uint32_t initialized;
    ProcessManager *process_manager;
    MemoryManager *memory_manager;
    VirtualMemoryManager *virtual_memory_manager;
} ProcessLifecycle;

/* Zero-initialize the coordinator before its first initialization. */
ProcessResult process_lifecycle_initialize(ProcessLifecycle *lifecycle,
                                           ProcessManager *process_manager,
                                           MemoryManager *memory_manager);
ProcessResult process_lifecycle_initialize_with_virtual_memory(
    ProcessLifecycle *lifecycle,
    ProcessManager *process_manager,
    MemoryManager *memory_manager,
    VirtualMemoryManager *virtual_memory_manager);
void process_lifecycle_shutdown(ProcessLifecycle *lifecycle);
ProcessResult process_lifecycle_terminate(ProcessLifecycle *lifecycle,
                                         ProcessId pid,
                                         int exit_code,
                                         const char *reason);

#endif
