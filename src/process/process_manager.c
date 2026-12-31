#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <windows.h>
#endif

#include "logger.h"
#include "process_manager.h"

static uint64_t current_time_ms(void)
{
#ifdef _WIN32
    return (uint64_t)GetTickCount();
#else
    struct timespec now;

    if (timespec_get(&now, TIME_UTC) != TIME_UTC) {
        return 0;
    }
    return (uint64_t)now.tv_sec * UINT64_C(1000)
        + (uint64_t)now.tv_nsec / UINT64_C(1000000);
#endif
}

static time_t current_timestamp(void)
{
    time_t timestamp = time(NULL);
    return timestamp == (time_t)-1 ? 0 : timestamp;
}

const char *process_state_name(ProcessState state)
{
    switch (state) {
    case PROCESS_STATE_NEW:
        return "NEW";
    case PROCESS_STATE_READY:
        return "READY";
    case PROCESS_STATE_RUNNING:
        return "RUNNING";
    case PROCESS_STATE_WAITING:
        return "WAITING";
    case PROCESS_STATE_SUSPENDED:
        return "SUSPENDED";
    case PROCESS_STATE_TERMINATED:
        return "TERMINATED";
    default:
        return "UNKNOWN";
    }
}

int process_state_transition_is_valid(ProcessState from, ProcessState to)
{
    switch (from) {
    case PROCESS_STATE_NEW:
        return to == PROCESS_STATE_READY;
    case PROCESS_STATE_READY:
        return to == PROCESS_STATE_RUNNING
            || to == PROCESS_STATE_SUSPENDED
            || to == PROCESS_STATE_TERMINATED;
    case PROCESS_STATE_RUNNING:
        return to == PROCESS_STATE_WAITING
            || to == PROCESS_STATE_TERMINATED;
    case PROCESS_STATE_WAITING:
        return to == PROCESS_STATE_READY
            || to == PROCESS_STATE_SUSPENDED
            || to == PROCESS_STATE_TERMINATED;
    case PROCESS_STATE_SUSPENDED:
        return to == PROCESS_STATE_READY || to == PROCESS_STATE_WAITING;
    case PROCESS_STATE_TERMINATED:
    default:
        return 0;
    }
}

const char *process_result_name(ProcessResult result)
{
    switch (result) {
    case PROCESS_RESULT_OK:
        return "success";
    case PROCESS_RESULT_INVALID_ARGUMENT:
        return "invalid process-manager argument";
    case PROCESS_RESULT_INVALID_NAME:
        return "invalid process name";
    case PROCESS_RESULT_NAME_TOO_LONG:
        return "process name is too long";
    case PROCESS_RESULT_INVALID_PRIORITY:
        return "priority is outside the supported range";
    case PROCESS_RESULT_INVALID_BURST:
        return "CPU burst is outside the supported range";
    case PROCESS_RESULT_INVALID_MEMORY:
        return "memory requirement is outside the supported range";
    case PROCESS_RESULT_TABLE_FULL:
        return "process table is full";
    case PROCESS_RESULT_PID_EXHAUSTED:
        return "process IDs are exhausted";
    case PROCESS_RESULT_NOT_FOUND:
        return "process ID was not found";
    case PROCESS_RESULT_ALREADY_TERMINATED:
        return "process is already terminated";
    case PROCESS_RESULT_INVALID_STATE:
        return "operation is not valid for the process state";
    case PROCESS_RESULT_INVALID_REASON:
        return "termination reason is invalid or too long";
    case PROCESS_RESULT_LIFECYCLE_CLEANUP_FAILED:
        return "process memory cleanup failed; process was not terminated";
    case PROCESS_RESULT_LIFECYCLE_SETUP_FAILED:
        return "process address-space setup failed";
    default:
        return "unknown process-manager error";
    }
}

static int process_name_length(const char *name, size_t *length)
{
    size_t index = 0;

    if (name == NULL || length == NULL) {
        return 0;
    }
    while (index < SHADOW_PROCESS_NAME_CAPACITY && name[index] != '\0') {
        index++;
    }
    *length = index;
    return index < SHADOW_PROCESS_NAME_CAPACITY;
}

static int process_name_is_valid(const char *name, size_t length)
{
    size_t index;
    unsigned char first;

    if (length == 0) {
        return 0;
    }
    first = (unsigned char)name[0];
    if (!isalpha(first) && first != '_') {
        return 0;
    }
    for (index = 1; index < length; index++) {
        unsigned char character = (unsigned char)name[index];
        if (!isalnum(character) && character != '_' && character != '-') {
            return 0;
        }
    }
    return 1;
}

static int manager_is_initialized(const ProcessManager *manager)
{
    return manager != NULL && manager->initialized == 1;
}

static void log_process_result(LogLevel level, const char *event,
                               ProcessId pid)
{
    char message[96];
    (void)snprintf(message, sizeof(message), "%s PID=%lu", event,
                   (unsigned long)pid);
    logger_write(level, message);
}

ProcessResult process_manager_initialize(ProcessManager *manager)
{
    if (manager == NULL) {
        return PROCESS_RESULT_INVALID_ARGUMENT;
    }
    memset(manager, 0, sizeof(*manager));
    manager->initialized = 1;
    manager->next_pid = UINT64_C(1);
    manager->start_time_ms = current_time_ms();
    logger_write(LOG_LEVEL_INFO, "Process manager initialized");
    return PROCESS_RESULT_OK;
}

void process_manager_shutdown(ProcessManager *manager)
{
    if (!manager_is_initialized(manager)) {
        return;
    }
    logger_write(LOG_LEVEL_INFO, "Process manager shut down");
    memset(manager, 0, sizeof(*manager));
}

static ProcessControlBlock *find_process_mutable(ProcessManager *manager,
                                                 ProcessId pid)
{
    size_t index;

    if (!manager_is_initialized(manager) || pid == 0) {
        return NULL;
    }
    for (index = 0; index < SHADOW_PROCESS_CAPACITY; index++) {
        if (manager->processes[index].occupied
            && manager->processes[index].pid == pid) {
            return &manager->processes[index];
        }
    }
    return NULL;
}

const ProcessControlBlock *process_manager_find(const ProcessManager *manager,
                                                ProcessId pid)
{
    size_t index;

    if (!manager_is_initialized(manager) || pid == 0) {
        return NULL;
    }
    for (index = 0; index < SHADOW_PROCESS_CAPACITY; index++) {
        if (manager->processes[index].occupied
            && manager->processes[index].pid == pid) {
            return &manager->processes[index];
        }
    }
    return NULL;
}

const ProcessControlBlock *process_manager_find_by_name(
    const ProcessManager *manager, const char *name)
{
    const ProcessControlBlock *match = NULL;
    size_t index;

    if (!manager_is_initialized(manager) || name == NULL) {
        return NULL;
    }
    for (index = 0; index < SHADOW_PROCESS_CAPACITY; index++) {
        const ProcessControlBlock *process = &manager->processes[index];
        if (process->occupied && process->state != PROCESS_STATE_TERMINATED
            && strcmp(process->name, name) == 0
            && (match == NULL || process->pid < match->pid)) {
            match = process;
        }
    }
    return match;
}

const ProcessControlBlock *process_manager_record_at(
    const ProcessManager *manager, size_t index)
{
    size_t slot;
    size_t record = 0;

    if (!manager_is_initialized(manager)) {
        return NULL;
    }
    for (slot = 0; slot < SHADOW_PROCESS_CAPACITY; slot++) {
        if (manager->processes[slot].occupied) {
            if (record == index) {
                return &manager->processes[slot];
            }
            record++;
        }
    }
    return NULL;
}

static int terminated_process_can_be_reclaimed(
    const ProcessManager *manager, const ProcessControlBlock *process)
{
    return manager->can_reclaim_terminated == NULL
        || manager->can_reclaim_terminated(manager->lifecycle_context,
                                            process->pid);
}

static size_t find_reusable_slot(const ProcessManager *manager)
{
    size_t index;

    for (index = 0; index < SHADOW_PROCESS_CAPACITY; index++) {
        if (!manager->processes[index].occupied) {
            return index;
        }
    }
    for (index = 0; index < SHADOW_PROCESS_CAPACITY; index++) {
        if (manager->processes[index].occupied
            && manager->processes[index].state == PROCESS_STATE_TERMINATED
            && terminated_process_can_be_reclaimed(
                manager, &manager->processes[index])) {
            return index;
        }
    }
    return SHADOW_PROCESS_CAPACITY;
}

static int slot_is_reusable(const ProcessManager *manager, size_t slot)
{
    const ProcessControlBlock *process;

    if (slot >= SHADOW_PROCESS_CAPACITY) {
        return 0;
    }
    process = &manager->processes[slot];
    return !process->occupied
        || (process->state == PROCESS_STATE_TERMINATED
            && terminated_process_can_be_reclaimed(manager, process));
}

ProcessResult process_manager_create(ProcessManager *manager,
                                     const char *name,
                                     uint32_t priority,
                                     uint32_t cpu_burst_time,
                                     uint32_t memory_requirement_kb,
                                     ProcessId *created_pid)
{
    ProcessControlBlock process;
    uint64_t candidate_pid;
    size_t name_length;
    size_t slot;

    if (!manager_is_initialized(manager) || created_pid == NULL) {
        return PROCESS_RESULT_INVALID_ARGUMENT;
    }
    if (!process_name_length(name, &name_length)) {
        logger_write(LOG_LEVEL_WARNING, "Invalid process name rejected");
        return name != NULL ? PROCESS_RESULT_NAME_TOO_LONG
                            : PROCESS_RESULT_INVALID_NAME;
    }
    if (!process_name_is_valid(name, name_length)) {
        logger_write(LOG_LEVEL_WARNING, "Invalid process name rejected");
        return PROCESS_RESULT_INVALID_NAME;
    }
    if (priority > SHADOW_PROCESS_PRIORITY_MAX) {
        logger_write(LOG_LEVEL_WARNING, "Invalid process priority rejected");
        return PROCESS_RESULT_INVALID_PRIORITY;
    }
    if (cpu_burst_time < SHADOW_PROCESS_CPU_BURST_MIN
        || cpu_burst_time > SHADOW_PROCESS_CPU_BURST_MAX) {
        logger_write(LOG_LEVEL_WARNING, "Invalid process CPU burst rejected");
        return PROCESS_RESULT_INVALID_BURST;
    }
    if (memory_requirement_kb < SHADOW_PROCESS_MEMORY_MIN_KB
        || memory_requirement_kb > SHADOW_PROCESS_MEMORY_MAX_KB) {
        logger_write(LOG_LEVEL_WARNING, "Invalid process memory request rejected");
        return PROCESS_RESULT_INVALID_MEMORY;
    }

    slot = find_reusable_slot(manager);
    if (slot == SHADOW_PROCESS_CAPACITY) {
        logger_write(LOG_LEVEL_ERROR, "Process table capacity reached");
        return PROCESS_RESULT_TABLE_FULL;
    }
    if (manager->next_pid == 0 || manager->next_pid > UINT32_MAX) {
        logger_write(LOG_LEVEL_ERROR, "Process ID space exhausted");
        return PROCESS_RESULT_PID_EXHAUSTED;
    }

    candidate_pid = manager->next_pid;
    memset(&process, 0, sizeof(process));
    process.pid = (ProcessId)candidate_pid;
    memcpy(process.name, name, name_length);
    process.name[name_length] = '\0';
    process.state = PROCESS_STATE_NEW;
    process.suspended_from_state = PROCESS_STATE_NEW;
    process.priority = priority;
    process.cpu_burst_time = cpu_burst_time;
    process.remaining_cpu_time = cpu_burst_time;
    process.memory_requirement_kb = memory_requirement_kb;
    {
        uint64_t now = current_time_ms();
        process.arrival_time_ms = now >= manager->start_time_ms
            ? now - manager->start_time_ms
            : 0;
    }
    process.creation_timestamp = current_timestamp();
    process.occupied = 1;

    if (!process_state_transition_is_valid(process.state, PROCESS_STATE_READY)) {
        return PROCESS_RESULT_INVALID_STATE;
    }
    process.state = PROCESS_STATE_READY;

    if (manager->creation_prepare != NULL) {
        ProcessResult preparation =
            manager->creation_prepare(manager->lifecycle_context, process.pid);
        if (preparation != PROCESS_RESULT_OK) {
            manager->creation_rollback(manager->lifecycle_context,
                                       process.pid);
            logger_write(LOG_LEVEL_ERROR,
                         "Process address-space preparation failed");
            return PROCESS_RESULT_LIFECYCLE_SETUP_FAILED;
        }
        if (manager->next_pid != candidate_pid || !slot_is_reusable(manager, slot)) {
            manager->next_pid = candidate_pid;
            manager->creation_rollback(manager->lifecycle_context, process.pid);
            logger_write(LOG_LEVEL_ERROR,
                         "Process creation rolled back after reservation changed");
            return PROCESS_RESULT_LIFECYCLE_SETUP_FAILED;
        }
    }
    manager->processes[slot] = process;
    manager->next_pid++;
    if (manager->creation_commit != NULL) {
        ProcessResult commit =
            manager->creation_commit(manager->lifecycle_context, process.pid);
        if (commit != PROCESS_RESULT_OK) {
            memset(&manager->processes[slot], 0,
                   sizeof(manager->processes[slot]));
            manager->next_pid = candidate_pid;
            manager->creation_rollback(manager->lifecycle_context,
                                       process.pid);
            logger_write(LOG_LEVEL_ERROR,
                         "Process creation rolled back after commit failure");
            return PROCESS_RESULT_LIFECYCLE_SETUP_FAILED;
        }
    }
    *created_pid = process.pid;
    log_process_result(LOG_LEVEL_INFO, "Process created", process.pid);
    return PROCESS_RESULT_OK;
}

static void account_running_time(ProcessControlBlock *process)
{
    uint64_t now = current_time_ms();
#ifdef _WIN32
    uint32_t elapsed = (uint32_t)now - (uint32_t)process->running_since_ms;
    process->execution_time_ms += elapsed;
#else
    if (now >= process->running_since_ms) {
        process->execution_time_ms += now - process->running_since_ms;
    }
#endif
    process->running_since_ms = 0;
}

static ProcessResult transition_process(ProcessControlBlock *process,
                                        ProcessState target_state,
                                        int exit_code,
                                        const char *termination_reason)
{
    if (!process_state_transition_is_valid(process->state, target_state)) {
        return process->state == PROCESS_STATE_TERMINATED
            ? PROCESS_RESULT_ALREADY_TERMINATED
            : PROCESS_RESULT_INVALID_STATE;
    }
    if (process->state == PROCESS_STATE_SUSPENDED
        && target_state != process->suspended_from_state) {
        return PROCESS_RESULT_INVALID_STATE;
    }
    if (process->state == PROCESS_STATE_RUNNING) {
        account_running_time(process);
    }
    if (target_state == PROCESS_STATE_RUNNING) {
        process->running_since_ms = current_time_ms();
    }
    if (target_state == PROCESS_STATE_SUSPENDED) {
        process->suspended_from_state = process->state;
    } else if (process->state == PROCESS_STATE_SUSPENDED) {
        process->suspended_from_state = PROCESS_STATE_NEW;
    }
    if (target_state == PROCESS_STATE_TERMINATED) {
        size_t reason_length = strlen(termination_reason);
        process->exit_code = exit_code;
        process->termination_timestamp = current_timestamp();
        memcpy(process->termination_reason, termination_reason,
               reason_length + 1);
    }
    process->state = target_state;
    return PROCESS_RESULT_OK;
}

ProcessResult process_manager_transition(ProcessManager *manager,
                                         ProcessId pid,
                                         ProcessState target_state)
{
    ProcessControlBlock *process = find_process_mutable(manager, pid);
    ProcessResult result;

    if (target_state == PROCESS_STATE_TERMINATED) {
        return process_manager_terminate(manager, pid, 0,
                                         "terminated by state transition");
    }
    if (process == NULL) {
        logger_write(LOG_LEVEL_WARNING, "Transition requested for unknown PID");
        return PROCESS_RESULT_NOT_FOUND;
    }
    result = transition_process(process, target_state, 0,
                               "terminated by state transition");
    if (result != PROCESS_RESULT_OK) {
        log_process_result(LOG_LEVEL_WARNING, "Invalid state transition",
                           pid);
        return result;
    }
    return PROCESS_RESULT_OK;
}

ProcessResult process_manager_set_lifecycle_hooks(
    ProcessManager *manager,
    void *context,
    ProcessTerminationCleanupHook termination_cleanup,
    ProcessTerminatedReclaimHook can_reclaim_terminated)
{
    if (manager_is_initialized(manager) && context == NULL
        && termination_cleanup == NULL && can_reclaim_terminated == NULL) {
        if (manager->creation_prepare != NULL
            || manager->creation_commit != NULL
            || manager->creation_rollback != NULL) {
            return PROCESS_RESULT_INVALID_ARGUMENT;
        }
        manager->lifecycle_context = NULL;
        manager->termination_cleanup = NULL;
        manager->can_reclaim_terminated = NULL;
        return PROCESS_RESULT_OK;
    }
    return process_manager_set_lifecycle_hooks_ex(
        manager, context, NULL, NULL, NULL, termination_cleanup,
        can_reclaim_terminated);
}

ProcessResult process_manager_set_lifecycle_hooks_ex(
    ProcessManager *manager,
    void *context,
    ProcessCreationPrepareHook creation_prepare,
    ProcessCreationCommitHook creation_commit,
    ProcessCreationRollbackHook creation_rollback,
    ProcessTerminationCleanupHook termination_cleanup,
    ProcessTerminatedReclaimHook can_reclaim_terminated)
{
    int clear_hooks = creation_prepare == NULL && creation_commit == NULL
        && creation_rollback == NULL
        && termination_cleanup == NULL && can_reclaim_terminated == NULL;

    if (!manager_is_initialized(manager)) {
        return PROCESS_RESULT_INVALID_ARGUMENT;
    }
    if (clear_hooks) {
        if (context == NULL || manager->lifecycle_context != context) {
            return PROCESS_RESULT_INVALID_ARGUMENT;
        }
        manager->lifecycle_context = NULL;
        manager->creation_prepare = NULL;
        manager->creation_commit = NULL;
        manager->creation_rollback = NULL;
        manager->termination_cleanup = NULL;
        manager->can_reclaim_terminated = NULL;
        return PROCESS_RESULT_OK;
    }
    if (context == NULL
        || ((creation_prepare == NULL) != (creation_rollback == NULL))
        || ((creation_prepare == NULL) != (creation_commit == NULL))
        || ((termination_cleanup == NULL)
            != (can_reclaim_terminated == NULL))
        || (manager->lifecycle_context != NULL
            && manager->lifecycle_context != context)
        || (manager->lifecycle_context == NULL
            && (manager->creation_prepare != NULL
                || manager->creation_commit != NULL
                || manager->creation_rollback != NULL
                || manager->termination_cleanup != NULL
                || manager->can_reclaim_terminated != NULL))) {
        return PROCESS_RESULT_INVALID_ARGUMENT;
    }
    manager->lifecycle_context = context;
    manager->creation_prepare = creation_prepare;
    manager->creation_commit = creation_commit;
    manager->creation_rollback = creation_rollback;
    manager->termination_cleanup = termination_cleanup;
    manager->can_reclaim_terminated = can_reclaim_terminated;
    return PROCESS_RESULT_OK;
}

ProcessResult process_manager_terminate(ProcessManager *manager,
                                        ProcessId pid,
                                        int exit_code,
                                        const char *reason)
{
    ProcessControlBlock *process = find_process_mutable(manager, pid);
    size_t reason_length = 0;
    ProcessResult result;

    if (process == NULL) {
        logger_write(LOG_LEVEL_WARNING, "Termination requested for unknown PID");
        return PROCESS_RESULT_NOT_FOUND;
    }
    if (reason == NULL) {
        return PROCESS_RESULT_INVALID_REASON;
    }
    while (reason_length < SHADOW_PROCESS_EXIT_REASON_CAPACITY
           && reason[reason_length] != '\0') {
        reason_length++;
    }
    if (reason_length == 0
        || reason_length == SHADOW_PROCESS_EXIT_REASON_CAPACITY) {
        return PROCESS_RESULT_INVALID_REASON;
    }
    if (!process_state_transition_is_valid(process->state,
                                           PROCESS_STATE_TERMINATED)) {
        return process->state == PROCESS_STATE_TERMINATED
            ? PROCESS_RESULT_ALREADY_TERMINATED
            : PROCESS_RESULT_INVALID_STATE;
    }
    if (manager->termination_cleanup != NULL) {
        result = manager->termination_cleanup(manager->lifecycle_context, pid);
        if (result != PROCESS_RESULT_OK) {
            log_process_result(LOG_LEVEL_ERROR,
                               "Process termination cleanup failed", pid);
            return result;
        }
    }
    result = transition_process(process, PROCESS_STATE_TERMINATED, exit_code,
                                reason);
    if (result != PROCESS_RESULT_OK) {
        log_process_result(LOG_LEVEL_WARNING, "Invalid termination request",
                           pid);
        return result;
    }
    log_process_result(LOG_LEVEL_INFO, "Process terminated", pid);
    return PROCESS_RESULT_OK;
}

ProcessResult process_manager_suspend(ProcessManager *manager, ProcessId pid)
{
    ProcessControlBlock *process = find_process_mutable(manager, pid);
    ProcessResult result;

    if (process == NULL) {
        logger_write(LOG_LEVEL_WARNING, "Suspension requested for unknown PID");
        return PROCESS_RESULT_NOT_FOUND;
    }
    result = transition_process(process, PROCESS_STATE_SUSPENDED, 0, "");
    if (result != PROCESS_RESULT_OK) {
        log_process_result(LOG_LEVEL_WARNING, "Invalid suspension request",
                           pid);
        return result;
    }
    log_process_result(LOG_LEVEL_INFO, "Process suspended", pid);
    return PROCESS_RESULT_OK;
}

ProcessResult process_manager_resume(ProcessManager *manager, ProcessId pid)
{
    ProcessControlBlock *process = find_process_mutable(manager, pid);
    ProcessState target_state;
    ProcessResult result;

    if (process == NULL) {
        logger_write(LOG_LEVEL_WARNING, "Resume requested for unknown PID");
        return PROCESS_RESULT_NOT_FOUND;
    }
    if (process->state != PROCESS_STATE_SUSPENDED) {
        log_process_result(LOG_LEVEL_WARNING, "Invalid resume request", pid);
        return process->state == PROCESS_STATE_TERMINATED
            ? PROCESS_RESULT_ALREADY_TERMINATED
            : PROCESS_RESULT_INVALID_STATE;
    }
    target_state = process->suspended_from_state;
    result = transition_process(process, target_state, 0, "");
    if (result != PROCESS_RESULT_OK) {
        log_process_result(LOG_LEVEL_WARNING, "Invalid resume request", pid);
        return result;
    }
    log_process_result(LOG_LEVEL_INFO, "Process resumed", pid);
    return PROCESS_RESULT_OK;
}

void process_manager_get_statistics(const ProcessManager *manager,
                                    ProcessStatistics *statistics)
{
    size_t index;

    if (statistics == NULL) {
        return;
    }
    memset(statistics, 0, sizeof(*statistics));
    if (!manager_is_initialized(manager)) {
        return;
    }

    for (index = 0; index < SHADOW_PROCESS_CAPACITY; index++) {
        const ProcessControlBlock *process = &manager->processes[index];

        if (!process->occupied) {
            continue;
        }
        statistics->total_records++;
        switch (process->state) {
        case PROCESS_STATE_READY:
            statistics->ready_processes++;
            statistics->active_processes++;
            break;
        case PROCESS_STATE_RUNNING:
            statistics->running_processes++;
            statistics->active_processes++;
            break;
        case PROCESS_STATE_WAITING:
            statistics->waiting_processes++;
            statistics->active_processes++;
            break;
        case PROCESS_STATE_SUSPENDED:
            statistics->suspended_processes++;
            statistics->active_processes++;
            break;
        case PROCESS_STATE_TERMINATED:
            statistics->terminated_processes++;
            if (terminated_process_can_be_reclaimed(manager, process)) {
                statistics->reclaimable_terminated_slots++;
            }
            break;
        case PROCESS_STATE_NEW:
        default:
            break;
        }
    }
    statistics->available_slots =
        SHADOW_PROCESS_CAPACITY - statistics->total_records;
}
