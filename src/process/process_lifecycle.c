#include <string.h>

#include "logger.h"
#include "process_lifecycle.h"

#define PROCESS_LIFECYCLE_INITIALIZED UINT32_C(0x504C4331)

static int lifecycle_is_initialized(const ProcessLifecycle *lifecycle)
{
    return lifecycle != NULL
        && lifecycle->initialized == PROCESS_LIFECYCLE_INITIALIZED
        && lifecycle->process_manager != NULL
        && lifecycle->memory_manager != NULL;
}

static ProcessResult release_process_memory(void *context, ProcessId pid)
{
    ProcessLifecycle *lifecycle = context;
    MemoryResult result;

    if (!lifecycle_is_initialized(lifecycle)) {
        return PROCESS_RESULT_LIFECYCLE_CLEANUP_FAILED;
    }
    result = memory_manager_check_integrity(lifecycle->memory_manager);
    if (result != MEMORY_RESULT_OK) {
        logger_write(LOG_LEVEL_ERROR,
                     "Process termination blocked by invalid memory state");
        return PROCESS_RESULT_LIFECYCLE_CLEANUP_FAILED;
    }
    if (memory_manager_find_allocation(lifecycle->memory_manager, pid)
        == NULL) {
        return PROCESS_RESULT_OK;
    }
    result = memory_manager_free(lifecycle->memory_manager, pid);
    if (result != MEMORY_RESULT_OK) {
        logger_write(LOG_LEVEL_ERROR,
                     "Process termination blocked because memory release failed");
        return PROCESS_RESULT_LIFECYCLE_CLEANUP_FAILED;
    }
    logger_write(LOG_LEVEL_INFO, "Process memory released on termination");
    return PROCESS_RESULT_OK;
}

static int process_can_be_reclaimed(void *context, ProcessId pid)
{
    ProcessLifecycle *lifecycle = context;

    return lifecycle_is_initialized(lifecycle)
        && memory_manager_check_integrity(lifecycle->memory_manager)
               == MEMORY_RESULT_OK
        && memory_manager_find_allocation(lifecycle->memory_manager, pid)
               == NULL;
}

ProcessResult process_lifecycle_initialize(ProcessLifecycle *lifecycle,
                                           ProcessManager *process_manager,
                                           MemoryManager *memory_manager)
{
    ProcessResult result;

    if (lifecycle == NULL || process_manager == NULL
        || memory_manager == NULL) {
        return PROCESS_RESULT_INVALID_ARGUMENT;
    }
    if (lifecycle->initialized == PROCESS_LIFECYCLE_INITIALIZED) {
        return PROCESS_RESULT_INVALID_ARGUMENT;
    }
    if (process_manager->initialized != 1
        || memory_manager_check_integrity(memory_manager) != MEMORY_RESULT_OK
        || process_manager->lifecycle_context != NULL
        || process_manager->termination_cleanup != NULL
        || process_manager->can_reclaim_terminated != NULL) {
        return PROCESS_RESULT_INVALID_ARGUMENT;
    }

    memset(lifecycle, 0, sizeof(*lifecycle));
    lifecycle->process_manager = process_manager;
    lifecycle->memory_manager = memory_manager;
    lifecycle->initialized = PROCESS_LIFECYCLE_INITIALIZED;
    result = process_manager_set_lifecycle_hooks(
        process_manager, lifecycle, release_process_memory,
        process_can_be_reclaimed);
    if (result != PROCESS_RESULT_OK) {
        memset(lifecycle, 0, sizeof(*lifecycle));
        return result;
    }
    logger_write(LOG_LEVEL_INFO, "Process lifecycle coordinator initialized");
    return PROCESS_RESULT_OK;
}

void process_lifecycle_shutdown(ProcessLifecycle *lifecycle)
{
    if (!lifecycle_is_initialized(lifecycle)) {
        return;
    }
    (void)process_manager_set_lifecycle_hooks(
        lifecycle->process_manager, NULL, NULL, NULL);
    logger_write(LOG_LEVEL_INFO, "Process lifecycle coordinator shut down");
    memset(lifecycle, 0, sizeof(*lifecycle));
}

ProcessResult process_lifecycle_terminate(ProcessLifecycle *lifecycle,
                                         ProcessId pid,
                                         int exit_code,
                                         const char *reason)
{
    if (!lifecycle_is_initialized(lifecycle)) {
        return PROCESS_RESULT_INVALID_ARGUMENT;
    }
    return process_manager_terminate(lifecycle->process_manager, pid,
                                     exit_code, reason);
}
