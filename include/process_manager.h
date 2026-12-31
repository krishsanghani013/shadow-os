#ifndef SHADOW_PROCESS_MANAGER_H
#define SHADOW_PROCESS_MANAGER_H

#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "process.h"

typedef enum {
    PROCESS_RESULT_OK = 0,
    PROCESS_RESULT_INVALID_ARGUMENT,
    PROCESS_RESULT_INVALID_NAME,
    PROCESS_RESULT_NAME_TOO_LONG,
    PROCESS_RESULT_INVALID_PRIORITY,
    PROCESS_RESULT_INVALID_BURST,
    PROCESS_RESULT_INVALID_MEMORY,
    PROCESS_RESULT_TABLE_FULL,
    PROCESS_RESULT_PID_EXHAUSTED,
    PROCESS_RESULT_NOT_FOUND,
    PROCESS_RESULT_ALREADY_TERMINATED,
    PROCESS_RESULT_INVALID_STATE,
    PROCESS_RESULT_INVALID_REASON,
    PROCESS_RESULT_LIFECYCLE_CLEANUP_FAILED,
    PROCESS_RESULT_LIFECYCLE_SETUP_FAILED,
} ProcessResult;

typedef ProcessResult (*ProcessCreationPrepareHook)(void *context,
                                                    ProcessId pid);
typedef void (*ProcessCreationRollbackHook)(void *context, ProcessId pid);
typedef ProcessResult (*ProcessCreationCommitHook)(void *context,
                                                   ProcessId pid);
typedef ProcessResult (*ProcessTerminationCleanupHook)(void *context,
                                                       ProcessId pid);
typedef int (*ProcessTerminatedReclaimHook)(void *context, ProcessId pid);

typedef struct {
    size_t total_records;
    size_t active_processes;
    size_t ready_processes;
    size_t running_processes;
    size_t waiting_processes;
    size_t suspended_processes;
    size_t terminated_processes;
    size_t available_slots;
    size_t reclaimable_terminated_slots;
} ProcessStatistics;

typedef struct ProcessManager {
    unsigned int initialized;
    uint64_t next_pid;
    uint64_t start_time_ms;
    void *lifecycle_context;
    ProcessCreationPrepareHook creation_prepare;
    ProcessCreationCommitHook creation_commit;
    ProcessCreationRollbackHook creation_rollback;
    ProcessTerminationCleanupHook termination_cleanup;
    ProcessTerminatedReclaimHook can_reclaim_terminated;
    ProcessControlBlock processes[SHADOW_PROCESS_CAPACITY];
} ProcessManager;

/* The manager owns a fixed table. PID 0 is reserved; issued PIDs never wrap. */
ProcessResult process_manager_initialize(ProcessManager *manager);
void process_manager_shutdown(ProcessManager *manager);
ProcessResult process_manager_create(ProcessManager *manager,
                                     const char *name,
                                     uint32_t priority,
                                     uint32_t cpu_burst_time,
                                     uint32_t memory_requirement_kb,
                                     ProcessId *created_pid);
const ProcessControlBlock *process_manager_find(
    const ProcessManager *manager, ProcessId pid);
const ProcessControlBlock *process_manager_find_by_name(
    const ProcessManager *manager, const char *name);
const ProcessControlBlock *process_manager_record_at(
    const ProcessManager *manager, size_t index);
ProcessResult process_manager_transition(ProcessManager *manager,
                                         ProcessId pid,
                                         ProcessState target_state);
ProcessResult process_manager_set_lifecycle_hooks(
    ProcessManager *manager,
    void *context,
    ProcessTerminationCleanupHook termination_cleanup,
    ProcessTerminatedReclaimHook can_reclaim_terminated);
ProcessResult process_manager_set_lifecycle_hooks_ex(
    ProcessManager *manager,
    void *context,
    ProcessCreationPrepareHook creation_prepare,
    ProcessCreationCommitHook creation_commit,
    ProcessCreationRollbackHook creation_rollback,
    ProcessTerminationCleanupHook termination_cleanup,
    ProcessTerminatedReclaimHook can_reclaim_terminated);
ProcessResult process_manager_terminate(ProcessManager *manager,
                                        ProcessId pid,
                                        int exit_code,
                                        const char *reason);
ProcessResult process_manager_suspend(ProcessManager *manager,
                                     ProcessId pid);
ProcessResult process_manager_resume(ProcessManager *manager,
                                    ProcessId pid);
void process_manager_get_statistics(const ProcessManager *manager,
                                    ProcessStatistics *statistics);
const char *process_result_name(ProcessResult result);

#endif
