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

static ProcessResult prepare_process_address_space(void *context,
                                                   ProcessId pid)
{
    ProcessLifecycle *lifecycle = context;
    VMResult result;

    if (!lifecycle_is_initialized(lifecycle)
        || lifecycle->virtual_memory_manager == NULL) {
        return PROCESS_RESULT_LIFECYCLE_SETUP_FAILED;
    }
    result = virtual_memory_prepare_process(
        lifecycle->virtual_memory_manager, pid);
    return result == VM_RESULT_OK
        ? PROCESS_RESULT_OK
        : PROCESS_RESULT_LIFECYCLE_SETUP_FAILED;
}

static void rollback_process_address_space(void *context, ProcessId pid)
{
    ProcessLifecycle *lifecycle = context;

    if (lifecycle_is_initialized(lifecycle)
        && lifecycle->virtual_memory_manager != NULL) {
        virtual_memory_rollback_process_creation(
            lifecycle->virtual_memory_manager, pid);
    }
}

static ProcessResult commit_process_address_space(void *context, ProcessId pid)
{
    ProcessLifecycle *lifecycle = context;
    VMResult result;

    if (lifecycle_is_initialized(lifecycle)
        && lifecycle->virtual_memory_manager != NULL) {
        result = virtual_memory_commit_process_creation(
            lifecycle->virtual_memory_manager, pid);
        return result == VM_RESULT_OK
            ? PROCESS_RESULT_OK
            : PROCESS_RESULT_LIFECYCLE_SETUP_FAILED;
    }
    return PROCESS_RESULT_LIFECYCLE_SETUP_FAILED;
}

static ProcessResult release_process_memory(void *context, ProcessId pid)
{
    ProcessLifecycle *lifecycle = context;
    MemoryManager memory_snapshot;
    int has_contiguous_allocation;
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
    if (lifecycle->virtual_memory_manager != NULL
        && virtual_memory_can_release_process(
               lifecycle->virtual_memory_manager, pid)
               != VM_RESULT_OK) {
        logger_write(LOG_LEVEL_ERROR,
                     "Process termination blocked by invalid virtual-memory state");
        return PROCESS_RESULT_LIFECYCLE_CLEANUP_FAILED;
    }
    has_contiguous_allocation =
        memory_manager_find_allocation(lifecycle->memory_manager, pid) != NULL;
    if (has_contiguous_allocation) {
        memory_snapshot = *lifecycle->memory_manager;
        result = memory_manager_free(lifecycle->memory_manager, pid);
        if (result != MEMORY_RESULT_OK) {
            logger_write(
                LOG_LEVEL_ERROR,
                "Process termination blocked because memory release failed");
            return PROCESS_RESULT_LIFECYCLE_CLEANUP_FAILED;
        }
    }
    if (lifecycle->virtual_memory_manager != NULL) {
        VMResult vm_result = virtual_memory_release_process(
            lifecycle->virtual_memory_manager, pid);
        if (vm_result != VM_RESULT_OK) {
            if (has_contiguous_allocation) {
                *lifecycle->memory_manager = memory_snapshot;
            }
            logger_write(
                LOG_LEVEL_ERROR,
                "Process termination cleanup was rolled back after VM failure");
            return PROCESS_RESULT_LIFECYCLE_CLEANUP_FAILED;
        }
    }
    if (has_contiguous_allocation || lifecycle->virtual_memory_manager != NULL) {
        logger_write(LOG_LEVEL_INFO, "Process memory released on termination");
    }
    return PROCESS_RESULT_OK;
}

static int process_can_be_reclaimed(void *context, ProcessId pid)
{
    ProcessLifecycle *lifecycle = context;

    if (!lifecycle_is_initialized(lifecycle)
        || memory_manager_check_integrity(lifecycle->memory_manager)
               != MEMORY_RESULT_OK
        || memory_manager_find_allocation(lifecycle->memory_manager, pid)
               != NULL) {
        return 0;
    }
    return lifecycle->virtual_memory_manager == NULL
        || virtual_memory_can_release_process(
               lifecycle->virtual_memory_manager, pid)
               == VM_RESULT_ADDRESS_SPACE_NOT_FOUND;
}

ProcessResult process_lifecycle_initialize(ProcessLifecycle *lifecycle,
                                           ProcessManager *process_manager,
                                           MemoryManager *memory_manager)
{
    return process_lifecycle_initialize_with_virtual_memory(
        lifecycle, process_manager, memory_manager, NULL);
}

ProcessResult process_lifecycle_initialize_with_virtual_memory(
    ProcessLifecycle *lifecycle,
    ProcessManager *process_manager,
    MemoryManager *memory_manager,
    VirtualMemoryManager *virtual_memory_manager)
{
    ProcessResult result;
    ProcessStatistics statistics;
    VMStatistics vm_statistics;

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
        || process_manager->creation_prepare != NULL
        || process_manager->creation_commit != NULL
        || process_manager->creation_rollback != NULL
        || process_manager->termination_cleanup != NULL
        || process_manager->can_reclaim_terminated != NULL) {
        return PROCESS_RESULT_INVALID_ARGUMENT;
    }
    if (virtual_memory_manager != NULL) {
        process_manager_get_statistics(process_manager, &statistics);
        if (virtual_memory_manager->process_manager != process_manager
            || virtual_memory_check_integrity(virtual_memory_manager)
                   != VM_RESULT_OK
            || virtual_memory_get_statistics(virtual_memory_manager,
                                             &vm_statistics)
                   != VM_RESULT_OK
            || statistics.total_records != 0
            || vm_statistics.address_spaces != 0
            || vm_statistics.resident_pages != 0) {
            return PROCESS_RESULT_INVALID_ARGUMENT;
        }
    }

    memset(lifecycle, 0, sizeof(*lifecycle));
    lifecycle->process_manager = process_manager;
    lifecycle->memory_manager = memory_manager;
    lifecycle->virtual_memory_manager = virtual_memory_manager;
    lifecycle->initialized = PROCESS_LIFECYCLE_INITIALIZED;
    result = process_manager_set_lifecycle_hooks_ex(
        process_manager, lifecycle,
        virtual_memory_manager != NULL ? prepare_process_address_space : NULL,
        virtual_memory_manager != NULL ? commit_process_address_space : NULL,
        virtual_memory_manager != NULL ? rollback_process_address_space : NULL,
        release_process_memory, process_can_be_reclaimed);
    if (result != PROCESS_RESULT_OK) {
        memset(lifecycle, 0, sizeof(*lifecycle));
        return result;
    }
    logger_write(LOG_LEVEL_INFO, "Process lifecycle coordinator initialized");
    return PROCESS_RESULT_OK;
}

void process_lifecycle_shutdown(ProcessLifecycle *lifecycle)
{
    ProcessResult result;

    if (!lifecycle_is_initialized(lifecycle)) {
        return;
    }
    result = process_manager_set_lifecycle_hooks_ex(
        lifecycle->process_manager, lifecycle, NULL, NULL, NULL, NULL, NULL);
    if (result != PROCESS_RESULT_OK
        && lifecycle->process_manager->initialized == 1) {
        logger_write(LOG_LEVEL_ERROR,
                     "Process lifecycle hooks could not be detached");
        return;
    }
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
