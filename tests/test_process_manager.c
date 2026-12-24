#include <stdio.h>
#include <string.h>
#include <time.h>

#include "process_manager.h"

static int fail(const char *message)
{
    fprintf(stderr, "Process manager test failed: %s\n", message);
    return 1;
}

static int create_named(ProcessManager *manager, const char *name,
                        ProcessId *pid)
{
    return process_manager_create(manager, name, 5, 120, 256, pid)
        == PROCESS_RESULT_OK;
}

static int wait_for_cpu_time_ms(unsigned int milliseconds)
{
    clock_t start = clock();
    clock_t required = (clock_t)(((double)CLOCKS_PER_SEC * milliseconds)
                                 / 1000.0);

    if (start == (clock_t)-1) {
        return 0;
    }
    if (required < 1) {
        required = 1;
    }
    while ((clock() - start) < required) {
        if (clock() == (clock_t)-1) {
            return 0;
        }
    }
    return 1;
}

static int test_pid_and_creation(void)
{
    ProcessManager manager;
    ProcessId first;
    ProcessId second;
    ProcessId duplicate;
    ProcessId untouched = 777;
    const ProcessControlBlock *process;
    ProcessStatistics statistics;

    if (process_manager_initialize(&manager) != PROCESS_RESULT_OK) {
        return fail("manager initialization");
    }
    process_manager_get_statistics(&manager, &statistics);
    if (statistics.total_records != 0 || statistics.active_processes != 0
        || statistics.available_slots != SHADOW_PROCESS_CAPACITY) {
        return fail("empty-table statistics");
    }
    if (!create_named(&manager, "browser", &first)
        || !create_named(&manager, "editor", &second)
        || first != 1 || second != 2) {
        return fail("initial and unique PIDs");
    }

    process = process_manager_find(&manager, first);
    if (process == NULL || process->state != PROCESS_STATE_READY
        || process->cpu_burst_time != 120
        || process->remaining_cpu_time != 120
        || process->memory_requirement_kb != 256
        || process_manager_find(&manager, 0) != NULL
        || process_manager_find(&manager, UINT32_MAX) != NULL) {
        return fail("PCB initialization and PID lookup");
    }

    if (process_manager_create(
            &manager, "browser", SHADOW_PROCESS_PRIORITY_MAX,
            SHADOW_PROCESS_CPU_BURST_MAX, SHADOW_PROCESS_MEMORY_MAX_KB,
            &duplicate) != PROCESS_RESULT_OK
        || process_manager_find_by_name(&manager, "browser")->pid != first
        || process_manager_find(&manager, duplicate)->priority
               != SHADOW_PROCESS_PRIORITY_MAX
        || process_manager_find(&manager, duplicate)->cpu_burst_time
               != SHADOW_PROCESS_CPU_BURST_MAX
        || process_manager_find(&manager, duplicate)->memory_requirement_kb
               != SHADOW_PROCESS_MEMORY_MAX_KB) {
        return fail("duplicate names remain PID-distinguishable");
    }

    if (process_manager_create(&manager, "bad name", 1, 10, 4, &untouched)
            != PROCESS_RESULT_INVALID_NAME
        || process_manager_create(&manager, "", 1, 10, 4, &untouched)
            != PROCESS_RESULT_INVALID_NAME
        || process_manager_create(&manager,
                                  "abcdefghijklmnopqrstuvwxyzabcdefg",
                                  1, 10, 4, &untouched)
            != PROCESS_RESULT_NAME_TOO_LONG
        || process_manager_create(&manager, "browser", 32, 10, 4, &untouched)
            != PROCESS_RESULT_INVALID_PRIORITY
        || process_manager_create(&manager, "browser", 1, 0, 4, &untouched)
            != PROCESS_RESULT_INVALID_BURST
        || process_manager_create(&manager, "browser", 1, 1000001, 4,
                                  &untouched)
            != PROCESS_RESULT_INVALID_BURST
        || process_manager_create(&manager, "browser", 1, 10, 0, &untouched)
            != PROCESS_RESULT_INVALID_MEMORY
        || process_manager_create(&manager, "browser", 1, 10, 1048577,
                                  &untouched)
            != PROCESS_RESULT_INVALID_MEMORY
        || process_manager_create(&manager, "browser", 1, 10, 4, NULL)
            != PROCESS_RESULT_INVALID_ARGUMENT
        || untouched != 777) {
        return fail("invalid creation requests do not create or alter a PID");
    }

    process_manager_get_statistics(&manager, &statistics);
    if (statistics.total_records != 3 || statistics.active_processes != 3
        || statistics.ready_processes != 3
        || statistics.available_slots != SHADOW_PROCESS_CAPACITY - 3) {
        return fail("creation statistics");
    }
    process_manager_shutdown(&manager);
    return 0;
}

static int test_transition_matrix_and_suspend_resume(void)
{
    static const unsigned char expected[6][6] = {
        {0, 1, 0, 0, 0, 0},
        {0, 0, 1, 0, 1, 1},
        {0, 0, 0, 1, 0, 1},
        {0, 1, 0, 0, 1, 1},
        {0, 1, 0, 1, 0, 0},
        {0, 0, 0, 0, 0, 0}
    };
    ProcessManager manager;
    ProcessId ready_pid;
    ProcessId waiting_pid;
    ProcessId running_pid;
    int from;
    int to;

    for (from = PROCESS_STATE_NEW; from <= PROCESS_STATE_TERMINATED; from++) {
        for (to = PROCESS_STATE_NEW; to <= PROCESS_STATE_TERMINATED; to++) {
            if (process_state_transition_is_valid((ProcessState)from,
                                                  (ProcessState)to)
                != expected[from][to]) {
                return fail("complete legal/illegal transition matrix");
            }
        }
    }
    if (process_state_transition_is_valid((ProcessState)99,
                                          PROCESS_STATE_READY)
        || strcmp(process_state_name(PROCESS_STATE_SUSPENDED), "SUSPENDED")
               != 0
        || strcmp(process_state_name((ProcessState)99), "UNKNOWN") != 0) {
        return fail("state names and invalid enum handling");
    }

    if (process_manager_initialize(&manager) != PROCESS_RESULT_OK
        || !create_named(&manager, "ready", &ready_pid)
        || !create_named(&manager, "waiting", &waiting_pid)
        || !create_named(&manager, "running", &running_pid)) {
        return fail("state test process setup");
    }
    if (process_manager_transition(&manager, waiting_pid,
                                   PROCESS_STATE_RUNNING)
            != PROCESS_RESULT_OK
        || process_manager_transition(&manager, waiting_pid,
                                      PROCESS_STATE_WAITING)
               != PROCESS_RESULT_OK
        || process_manager_suspend(&manager, waiting_pid)
               != PROCESS_RESULT_OK
        || process_manager_find(&manager, waiting_pid)->state
               != PROCESS_STATE_SUSPENDED) {
        return fail("READY -> RUNNING -> WAITING -> SUSPENDED");
    }
    if (process_manager_resume(&manager, waiting_pid) != PROCESS_RESULT_OK
        || process_manager_find(&manager, waiting_pid)->state
               != PROCESS_STATE_WAITING) {
        return fail("WAITING suspension restores WAITING");
    }

    if (process_manager_suspend(&manager, ready_pid) != PROCESS_RESULT_OK
        || process_manager_find(&manager, ready_pid)->state
               != PROCESS_STATE_SUSPENDED
        || process_manager_resume(&manager, ready_pid) != PROCESS_RESULT_OK
        || process_manager_find(&manager, ready_pid)->state
               != PROCESS_STATE_READY
        || process_manager_transition(&manager, waiting_pid,
                                      PROCESS_STATE_READY)
               != PROCESS_RESULT_OK
        || process_manager_transition(&manager, running_pid,
                                      PROCESS_STATE_RUNNING)
               != PROCESS_RESULT_OK
        || process_manager_suspend(&manager, running_pid)
               != PROCESS_RESULT_INVALID_STATE
        || process_manager_transition(&manager, ready_pid,
                                      PROCESS_STATE_WAITING)
               != PROCESS_RESULT_INVALID_STATE) {
        return fail("suspend/resume and controlled transitions");
    }

    if (process_manager_transition(&manager, ready_pid,
                                   PROCESS_STATE_SUSPENDED)
            != PROCESS_RESULT_OK
        || process_manager_transition(&manager, ready_pid,
                                      PROCESS_STATE_WAITING)
               != PROCESS_RESULT_INVALID_STATE
        || process_manager_transition(&manager, ready_pid,
                                      PROCESS_STATE_READY)
               != PROCESS_RESULT_OK) {
        return fail("suspended process can only return to saved state");
    }
    process_manager_shutdown(&manager);
    return 0;
}

static int test_running_time_accounting(void)
{
    ProcessManager manager;
    ProcessId pid;
    const ProcessControlBlock *process;
    uint64_t first_accumulated;
    uint64_t suspended_accumulated;

    if (process_manager_initialize(&manager) != PROCESS_RESULT_OK
        || !create_named(&manager, "timed", &pid)) {
        return fail("running-time process setup");
    }
    if (process_manager_transition(&manager, pid, PROCESS_STATE_RUNNING)
            != PROCESS_RESULT_OK
        || !wait_for_cpu_time_ms(60)
        || process_manager_transition(&manager, pid, PROCESS_STATE_WAITING)
               != PROCESS_RESULT_OK) {
        return fail("running time accrued before WAITING");
    }
    process = process_manager_find(&manager, pid);
    if (process == NULL || process->execution_time_ms < 20
        || process->running_since_ms != 0) {
        return fail("running interval recorded on WAITING transition");
    }
    first_accumulated = process->execution_time_ms;
    if (!wait_for_cpu_time_ms(40)
        || process_manager_transition(&manager, pid, PROCESS_STATE_WAITING)
               != PROCESS_RESULT_INVALID_STATE
        || process_manager_find(&manager, pid)->execution_time_ms
               != first_accumulated) {
        return fail("repeated WAITING transition does not recount elapsed time");
    }

    if (process_manager_transition(&manager, pid, PROCESS_STATE_READY)
            != PROCESS_RESULT_OK
        || process_manager_transition(&manager, pid, PROCESS_STATE_RUNNING)
               != PROCESS_RESULT_OK
        || !wait_for_cpu_time_ms(60)
        || process_manager_suspend(&manager, pid)
               != PROCESS_RESULT_INVALID_STATE
        || process_manager_transition(&manager, pid, PROCESS_STATE_WAITING)
               != PROCESS_RESULT_OK) {
        return fail("second RUNNING interval and invalid running suspend");
    }
    process = process_manager_find(&manager, pid);
    if (process == NULL || process->execution_time_ms < first_accumulated + 20
        || process->running_since_ms != 0) {
        return fail("separate running intervals are accumulated");
    }
    suspended_accumulated = process->execution_time_ms;

    if (process_manager_suspend(&manager, pid) != PROCESS_RESULT_OK
        || !wait_for_cpu_time_ms(60)
        || process_manager_resume(&manager, pid) != PROCESS_RESULT_OK) {
        return fail("suspend and resume around an idle interval");
    }
    process = process_manager_find(&manager, pid);
    if (process == NULL || process->state != PROCESS_STATE_WAITING
        || process->execution_time_ms != suspended_accumulated
        || process->running_since_ms != 0) {
        return fail("suspended interval is excluded from running time");
    }

    if (process_manager_transition(&manager, pid, PROCESS_STATE_READY)
            != PROCESS_RESULT_OK
        || process_manager_transition(&manager, pid, PROCESS_STATE_RUNNING)
               != PROCESS_RESULT_OK
        || !wait_for_cpu_time_ms(60)
        || process_manager_terminate(&manager, pid, 0, "timed completion")
               != PROCESS_RESULT_OK) {
        return fail("running time accounted on termination");
    }
    process = process_manager_find(&manager, pid);
    if (process == NULL || process->state != PROCESS_STATE_TERMINATED
        || process->execution_time_ms < suspended_accumulated + 20
        || process->running_since_ms != 0) {
        return fail("termination closes active running interval exactly once");
    }
    first_accumulated = process->execution_time_ms;
    if (process_manager_terminate(&manager, pid, 0, "repeat")
            != PROCESS_RESULT_ALREADY_TERMINATED
        || process_manager_transition(&manager, pid, PROCESS_STATE_READY)
               != PROCESS_RESULT_ALREADY_TERMINATED
        || process_manager_find(&manager, pid)->execution_time_ms
               != first_accumulated) {
        return fail("repeated invalid transitions do not double-count time");
    }

    process_manager_shutdown(&manager);
    return 0;
}

static int test_termination_and_statistics(void)
{
    ProcessManager manager;
    ProcessId ready_pid;
    ProcessId running_pid;
    ProcessId waiting_pid;
    ProcessId suspended_pid;
    ProcessId second_running_pid;
    const ProcessControlBlock *terminated;
    ProcessStatistics statistics;

    if (process_manager_initialize(&manager) != PROCESS_RESULT_OK
        || !create_named(&manager, "ready", &ready_pid)
        || !create_named(&manager, "running", &running_pid)
        || !create_named(&manager, "waiting", &waiting_pid)
        || !create_named(&manager, "suspended", &suspended_pid)
        || !create_named(&manager, "running2", &second_running_pid)) {
        return fail("statistics test process setup");
    }

    if (process_manager_transition(&manager, running_pid,
                                   PROCESS_STATE_RUNNING)
            != PROCESS_RESULT_OK
        || process_manager_transition(&manager, running_pid,
                                      PROCESS_STATE_WAITING)
               != PROCESS_RESULT_OK
        || process_manager_transition(&manager, waiting_pid,
                                      PROCESS_STATE_RUNNING)
               != PROCESS_RESULT_OK
        || process_manager_transition(&manager, waiting_pid,
                                      PROCESS_STATE_WAITING)
               != PROCESS_RESULT_OK
        || process_manager_transition(&manager, waiting_pid,
                                      PROCESS_STATE_READY)
               != PROCESS_RESULT_OK
        || process_manager_suspend(&manager, suspended_pid)
               != PROCESS_RESULT_OK) {
        return fail("construct mixed process states");
    }
    process_manager_get_statistics(&manager, &statistics);
    if (statistics.total_records != 5 || statistics.active_processes != 5
        || statistics.ready_processes != 3
        || statistics.waiting_processes != 1
        || statistics.suspended_processes != 1
        || statistics.running_processes != 0
        || statistics.terminated_processes != 0
        || statistics.available_slots != SHADOW_PROCESS_CAPACITY - 5) {
        return fail("mixed-state process statistics");
    }

    if (process_manager_terminate(&manager, ready_pid, 7, "test exit")
            != PROCESS_RESULT_OK
        || process_manager_find(&manager, ready_pid) == NULL
        || process_manager_find(&manager, ready_pid)->state
               != PROCESS_STATE_TERMINATED
        || process_manager_find(&manager, ready_pid)->exit_code != 7
        || strcmp(process_manager_find(&manager, ready_pid)
                      ->termination_reason,
                  "test exit") != 0
        || process_manager_terminate(&manager, ready_pid, 0, "again")
               != PROCESS_RESULT_ALREADY_TERMINATED
        || process_manager_terminate(&manager, UINT32_MAX, 0, "missing")
               != PROCESS_RESULT_NOT_FOUND
        || process_manager_terminate(&manager, suspended_pid, 0, "invalid")
               != PROCESS_RESULT_INVALID_STATE
        || process_manager_terminate(&manager, second_running_pid, 2, "")
               != PROCESS_RESULT_INVALID_REASON) {
        return fail("termination validation, metadata, and lookup");
    }

    if (process_manager_transition(&manager, second_running_pid,
                                   PROCESS_STATE_RUNNING)
            != PROCESS_RESULT_OK
        || process_manager_terminate(&manager, second_running_pid, 0,
                                     "scheduler completion")
               != PROCESS_RESULT_OK) {
        return fail("running process termination");
    }
    terminated = process_manager_find(&manager, second_running_pid);
    if (terminated == NULL || terminated->running_since_ms != 0
        || terminated->termination_timestamp == 0) {
        return fail("running execution and termination information");
    }

    process_manager_get_statistics(&manager, &statistics);
    if (statistics.total_records != 5 || statistics.active_processes != 3
        || statistics.terminated_processes != 2
        || statistics.reclaimable_terminated_slots != 2
        || statistics.available_slots != SHADOW_PROCESS_CAPACITY - 5) {
        return fail("terminated-record statistics");
    }
    process_manager_shutdown(&manager);
    return 0;
}

static int test_capacity_reclamation_and_pid_overflow(void)
{
    ProcessManager manager;
    ProcessManager overflow_manager;
    ProcessStatistics statistics;
    ProcessId pid;
    ProcessId reclaimed_pids[2];
    size_t index;

    if (process_manager_initialize(&manager) != PROCESS_RESULT_OK) {
        return fail("capacity manager initialization");
    }
    for (index = 0; index < SHADOW_PROCESS_CAPACITY; index++) {
        char name[SHADOW_PROCESS_NAME_CAPACITY];
        (void)snprintf(name, sizeof(name), "task%u", (unsigned)index);
        if (process_manager_create(&manager, name, 1, 10, 1, &pid)
            != PROCESS_RESULT_OK) {
            return fail("filling process table");
        }
    }
    process_manager_get_statistics(&manager, &statistics);
    if (statistics.total_records != SHADOW_PROCESS_CAPACITY
        || statistics.active_processes != SHADOW_PROCESS_CAPACITY
        || statistics.available_slots != 0
        || process_manager_create(&manager, "overflow", 1, 10, 1, &pid)
               != PROCESS_RESULT_TABLE_FULL) {
        return fail("full-table rejection and statistics");
    }

    if (process_manager_terminate(&manager, 2, 0, "free slot")
            != PROCESS_RESULT_OK
        || process_manager_terminate(&manager, 4, 0, "free slot")
               != PROCESS_RESULT_OK
        || process_manager_create(&manager, "replacement1", 1, 10, 1,
                                  &reclaimed_pids[0])
               != PROCESS_RESULT_OK
        || process_manager_create(&manager, "replacement2", 1, 10, 1,
                                  &reclaimed_pids[1])
               != PROCESS_RESULT_OK
        || reclaimed_pids[0] != SHADOW_PROCESS_CAPACITY + 1
        || reclaimed_pids[1] != SHADOW_PROCESS_CAPACITY + 2
        || process_manager_find(&manager, 2) != NULL
        || process_manager_find(&manager, 4) != NULL
        || process_manager_find(&manager, 1) == NULL
        || strcmp(process_manager_find(&manager, 1)->name, "task0") != 0
        || process_manager_find(&manager, 1)->state != PROCESS_STATE_READY
        || process_manager_find(&manager, 3) == NULL
        || strcmp(process_manager_find(&manager, 3)->name, "task2") != 0
        || process_manager_find(&manager, 3)->state != PROCESS_STATE_READY
        || process_manager_find(&manager, reclaimed_pids[0]) == NULL
        || process_manager_find(&manager, reclaimed_pids[1]) == NULL) {
        return fail("terminated slot reclaimed without PID reuse");
    }
    process_manager_get_statistics(&manager, &statistics);
    if (statistics.total_records != SHADOW_PROCESS_CAPACITY
        || statistics.terminated_processes != 0
        || statistics.available_slots != 0) {
        return fail("statistics after terminated-slot reclamation");
    }
    if (process_manager_terminate(&manager, reclaimed_pids[0], 0,
                                 "second reclaim")
            != PROCESS_RESULT_OK
        || process_manager_create(&manager, "replacement3", 1, 10, 1, &pid)
               != PROCESS_RESULT_OK
        || pid != SHADOW_PROCESS_CAPACITY + 3
        || process_manager_find(&manager, reclaimed_pids[0]) != NULL
        || process_manager_find(&manager, 1) == NULL
        || process_manager_find(&manager, 3) == NULL) {
        return fail("repeated reclamation preserves active slots and PID order");
    }
    process_manager_shutdown(&manager);

    if (process_manager_initialize(&overflow_manager) != PROCESS_RESULT_OK) {
        return fail("PID overflow manager initialization");
    }
    overflow_manager.next_pid = (uint64_t)UINT32_MAX - 1;
    if (process_manager_create(&overflow_manager, "lastone", 1, 1, 1, &pid)
            != PROCESS_RESULT_OK
        || pid != UINT32_MAX - 1
        || process_manager_create(&overflow_manager, "lastpid", 1, 1, 1,
                                  &pid)
               != PROCESS_RESULT_OK
        || pid != UINT32_MAX
        || process_manager_create(&overflow_manager, "exhausted", 1, 1, 1,
                                  &pid)
               != PROCESS_RESULT_PID_EXHAUSTED) {
        return fail("PID exhaustion without wraparound or reuse");
    }
    process_manager_shutdown(&overflow_manager);
    return 0;
}

int main(void)
{
    if (test_pid_and_creation() != 0
        || test_transition_matrix_and_suspend_resume() != 0
        || test_running_time_accounting() != 0
        || test_termination_and_statistics() != 0
        || test_capacity_reclamation_and_pid_overflow() != 0) {
        return 1;
    }
    puts("Process manager tests passed.");
    return 0;
}
