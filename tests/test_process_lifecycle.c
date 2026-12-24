#include <stdio.h>
#include <string.h>

#include "memory_manager.h"
#include "process_lifecycle.h"
#include "process_manager.h"

typedef struct {
    ProcessManager processes;
    MemoryManager memory;
    ProcessLifecycle lifecycle;
} LifecycleFixture;

static int fail(const char *message)
{
    fprintf(stderr, "Process lifecycle test failed: %s\n", message);
    return 1;
}

static int fixture_initialize(LifecycleFixture *fixture)
{
    memset(fixture, 0, sizeof(*fixture));
    return process_manager_initialize(&fixture->processes) == PROCESS_RESULT_OK
        && memory_manager_initialize_with_capacity(&fixture->memory, 4096)
               == MEMORY_RESULT_OK
        && process_lifecycle_initialize(&fixture->lifecycle,
                                        &fixture->processes,
                                        &fixture->memory)
               == PROCESS_RESULT_OK;
}

static void fixture_shutdown(LifecycleFixture *fixture)
{
    process_lifecycle_shutdown(&fixture->lifecycle);
    memory_manager_shutdown(&fixture->memory);
    process_manager_shutdown(&fixture->processes);
}

static int create_process(ProcessManager *manager, const char *name,
                          ProcessId *pid)
{
    return process_manager_create(manager, name, 5, 10, 128, pid)
        == PROCESS_RESULT_OK;
}

static int test_direct_termination_paths_release_memory(void)
{
    LifecycleFixture fixture;
    ProcessId direct_pid;
    ProcessId transition_pid;
    const ProcessControlBlock *process;
    MemoryStatistics statistics;
    uint64_t start_kb;

    if (!fixture_initialize(&fixture)
        || !create_process(&fixture.processes, "direct", &direct_pid)
        || !create_process(&fixture.processes, "transition", &transition_pid)
        || memory_manager_allocate(&fixture.memory, &fixture.processes,
                                   direct_pid, 256, &start_kb)
               != MEMORY_RESULT_OK
        || memory_manager_allocate(&fixture.memory, &fixture.processes,
                                   transition_pid, 384, &start_kb)
               != MEMORY_RESULT_OK) {
        fixture_shutdown(&fixture);
        return fail("direct termination fixture setup");
    }

    if (process_manager_terminate(&fixture.processes, direct_pid, 4,
                                  "direct API")
            != PROCESS_RESULT_OK
        || memory_manager_find_allocation(&fixture.memory, direct_pid) != NULL
        || process_manager_find(&fixture.processes, direct_pid)->state
               != PROCESS_STATE_TERMINATED
        || process_manager_transition(&fixture.processes, transition_pid,
                                      PROCESS_STATE_TERMINATED)
               != PROCESS_RESULT_OK
        || memory_manager_find_allocation(&fixture.memory, transition_pid)
               != NULL
        || memory_manager_get_statistics(&fixture.memory, &statistics)
               != MEMORY_RESULT_OK
        || statistics.allocated_memory_kb != 0
        || statistics.free_memory_kb != statistics.total_memory_kb) {
        fixture_shutdown(&fixture);
        return fail("both public termination APIs release allocations");
    }

    process = process_manager_find(&fixture.processes, direct_pid);
    if (process == NULL || process->exit_code != 4
        || strcmp(process->termination_reason, "direct API") != 0
        || process_manager_terminate(&fixture.processes, direct_pid, 0,
                                     "repeat")
               != PROCESS_RESULT_ALREADY_TERMINATED
        || process_manager_transition(&fixture.processes, direct_pid,
                                      PROCESS_STATE_TERMINATED)
               != PROCESS_RESULT_ALREADY_TERMINATED
        || memory_manager_find_allocation(&fixture.memory, direct_pid) != NULL) {
        fixture_shutdown(&fixture);
        return fail("repeated termination preserves cleaned state");
    }
    fixture_shutdown(&fixture);
    return 0;
}

static int test_cleanup_failure_keeps_process_active(void)
{
    LifecycleFixture fixture;
    ProcessId pid;
    const ProcessControlBlock *process;
    uint64_t start_kb;

    if (!fixture_initialize(&fixture)
        || !create_process(&fixture.processes, "atomic", &pid)
        || memory_manager_allocate(&fixture.memory, &fixture.processes, pid,
                                   128, &start_kb)
               != MEMORY_RESULT_OK) {
        fixture_shutdown(&fixture);
        return fail("atomic termination fixture setup");
    }

    fixture.memory.strategy = (MemoryAllocationStrategy)99;
    if (process_manager_terminate(&fixture.processes, pid, 0, "retry")
        != PROCESS_RESULT_LIFECYCLE_CLEANUP_FAILED) {
        fixture_shutdown(&fixture);
        return fail("cleanup failure is surfaced to the caller");
    }
    process = process_manager_find(&fixture.processes, pid);
    if (process == NULL || process->state != PROCESS_STATE_READY
        || memory_manager_find_allocation(&fixture.memory, pid) == NULL) {
        fixture_shutdown(&fixture);
        return fail("failed cleanup leaves process and allocation unchanged");
    }

    fixture.memory.strategy = MEMORY_STRATEGY_FIRST_FIT;
    if (process_manager_terminate(&fixture.processes, pid, 0, "retry")
            != PROCESS_RESULT_OK
        || memory_manager_find_allocation(&fixture.memory, pid) != NULL
        || process_manager_find(&fixture.processes, pid)->state
               != PROCESS_STATE_TERMINATED) {
        fixture_shutdown(&fixture);
        return fail("termination succeeds after cleanup condition is restored");
    }
    fixture_shutdown(&fixture);
    return 0;
}

static int test_terminated_slot_reuse_and_orphan_guard(void)
{
    LifecycleFixture fixture;
    ProcessId first_pid;
    ProcessId pid;
    ProcessId replacement_pid;
    ProcessStatistics statistics;
    uint64_t start_kb;
    size_t index;
    char name[SHADOW_PROCESS_NAME_CAPACITY];

    if (!fixture_initialize(&fixture)
        || !create_process(&fixture.processes, "held", &first_pid)
        || memory_manager_allocate(&fixture.memory, &fixture.processes,
                                   first_pid, 256, &start_kb)
               != MEMORY_RESULT_OK) {
        fixture_shutdown(&fixture);
        return fail("terminated-slot fixture setup");
    }
    for (index = 1; index < SHADOW_PROCESS_CAPACITY; index++) {
        (void)snprintf(name, sizeof(name), "fill%u", (unsigned)index);
        if (!create_process(&fixture.processes, name, &pid)) {
            fixture_shutdown(&fixture);
            return fail("fill table before coordinated slot reuse");
        }
    }
    if (process_manager_terminate(&fixture.processes, first_pid, 0,
                                  "cleaned")
            != PROCESS_RESULT_OK
        || memory_manager_find_allocation(&fixture.memory, first_pid) != NULL
        || process_manager_create(&fixture.processes, "replacement", 5, 10,
                                  128, &replacement_pid)
               != PROCESS_RESULT_OK
        || replacement_pid != SHADOW_PROCESS_CAPACITY + 1
        || process_manager_find(&fixture.processes, first_pid) != NULL) {
        fixture_shutdown(&fixture);
        return fail("cleaned terminated slot is safely reused");
    }
    fixture_shutdown(&fixture);

    if (!fixture_initialize(&fixture)
        || !create_process(&fixture.processes, "orphan", &first_pid)
        || memory_manager_allocate(&fixture.memory, &fixture.processes,
                                   first_pid, 256, &start_kb)
               != MEMORY_RESULT_OK) {
        fixture_shutdown(&fixture);
        return fail("orphan-guard fixture setup");
    }
    process_lifecycle_shutdown(&fixture.lifecycle);
    if (process_manager_terminate(&fixture.processes, first_pid, 0,
                                  "orphan simulation")
        != PROCESS_RESULT_OK
        || process_lifecycle_initialize(&fixture.lifecycle,
                                        &fixture.processes,
                                        &fixture.memory)
               != PROCESS_RESULT_OK) {
        fixture_shutdown(&fixture);
        return fail("simulate and rebind a legacy orphan allocation");
    }
    for (index = 1; index < SHADOW_PROCESS_CAPACITY; index++) {
        (void)snprintf(name, sizeof(name), "guard%u", (unsigned)index);
        if (!create_process(&fixture.processes, name, &pid)) {
            fixture_shutdown(&fixture);
            return fail("fill table with an unreclaimable terminated record");
        }
    }
    process_manager_get_statistics(&fixture.processes, &statistics);
    if (statistics.terminated_processes != 1
        || statistics.reclaimable_terminated_slots != 0
        || process_manager_create(&fixture.processes, "blocked", 5, 10, 128,
                                  &replacement_pid)
               != PROCESS_RESULT_TABLE_FULL
        || process_manager_find(&fixture.processes, first_pid) == NULL
        || memory_manager_find_allocation(&fixture.memory, first_pid) == NULL) {
        fixture_shutdown(&fixture);
        return fail("terminated record with allocation is not reclaimed");
    }
    if (memory_manager_free(&fixture.memory, first_pid) != MEMORY_RESULT_OK
        || process_manager_create(&fixture.processes, "afterfree", 5, 10, 128,
                                  &replacement_pid)
               != PROCESS_RESULT_OK
        || replacement_pid != SHADOW_PROCESS_CAPACITY + 1
        || process_manager_find(&fixture.processes, first_pid) != NULL) {
        fixture_shutdown(&fixture);
        return fail("slot becomes reclaimable after orphan allocation release");
    }
    fixture_shutdown(&fixture);
    return 0;
}

int main(void)
{
    if (test_direct_termination_paths_release_memory() != 0
        || test_cleanup_failure_keeps_process_active() != 0
        || test_terminated_slot_reuse_and_orphan_guard() != 0) {
        return 1;
    }
    puts("Process lifecycle tests passed.");
    return 0;
}
