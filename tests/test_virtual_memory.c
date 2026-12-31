#include <stdio.h>
#include <string.h>

#include "memory_manager.h"
#include "process_lifecycle.h"
#include "virtual_memory.h"

typedef struct {
    ProcessManager processes;
    MemoryManager memory;
    VirtualMemoryManager virtual_memory;
    ProcessLifecycle lifecycle;
} VMFixture;

typedef struct {
    ProcessManager *processes;
    VirtualMemoryManager *virtual_memory;
    size_t rollback_calls;
} RollbackProbe;

static ProcessResult prepare_then_change_reservation(void *context,
                                                     ProcessId pid)
{
    RollbackProbe *probe = context;
    VMResult result = virtual_memory_prepare_process(probe->virtual_memory,
                                                     pid);

    if (result != VM_RESULT_OK) {
        return PROCESS_RESULT_LIFECYCLE_SETUP_FAILED;
    }
    probe->processes->next_pid++;
    return PROCESS_RESULT_OK;
}

static ProcessResult prepare_address_space(void *context, ProcessId pid)
{
    RollbackProbe *probe = context;
    return virtual_memory_prepare_process(probe->virtual_memory, pid)
            == VM_RESULT_OK
        ? PROCESS_RESULT_OK
        : PROCESS_RESULT_LIFECYCLE_SETUP_FAILED;
}

static ProcessResult commit_nothing(void *context, ProcessId pid)
{
    (void)context;
    (void)pid;
    return PROCESS_RESULT_OK;
}

static ProcessResult commit_failure(void *context, ProcessId pid)
{
    (void)context;
    (void)pid;
    return PROCESS_RESULT_LIFECYCLE_SETUP_FAILED;
}

static void rollback_prepared_address_space(void *context, ProcessId pid)
{
    RollbackProbe *probe = context;

    probe->rollback_calls++;
    virtual_memory_rollback_process_creation(probe->virtual_memory, pid);
}

static ProcessResult cleanup_nothing(void *context, ProcessId pid)
{
    (void)context;
    (void)pid;
    return PROCESS_RESULT_OK;
}

static int can_reclaim_anything(void *context, ProcessId pid)
{
    (void)context;
    (void)pid;
    return 1;
}

static int fail(const char *message)
{
    fprintf(stderr, "Virtual-memory test failed: %s\n", message);
    return 1;
}

static int fixture_initialize(VMFixture *fixture, size_t frame_count)
{
    memset(fixture, 0, sizeof(*fixture));
    return process_manager_initialize(&fixture->processes) == PROCESS_RESULT_OK
        && memory_manager_initialize_with_capacity(&fixture->memory, 4096)
               == MEMORY_RESULT_OK
        && virtual_memory_manager_initialize_with_frames(
               &fixture->virtual_memory, &fixture->processes, frame_count)
               == VM_RESULT_OK
        && process_lifecycle_initialize_with_virtual_memory(
               &fixture->lifecycle, &fixture->processes, &fixture->memory,
               &fixture->virtual_memory)
               == PROCESS_RESULT_OK;
}

static void fixture_shutdown(VMFixture *fixture)
{
    process_lifecycle_shutdown(&fixture->lifecycle);
    virtual_memory_manager_shutdown(&fixture->virtual_memory);
    memory_manager_shutdown(&fixture->memory);
    process_manager_shutdown(&fixture->processes);
}

static int create_process(ProcessManager *manager, const char *name,
                          ProcessId *pid)
{
    return process_manager_create(manager, name, 5, 10, 128, pid)
        == PROCESS_RESULT_OK;
}

static int test_translation_tables_and_validation(void)
{
    VMFixture fixture;
    ProcessId pid;
    uint32_t physical_address = UINT32_MAX;
    VMPageTableEntry entry;
    VMAddressSpaceInfo info;
    VMStatistics statistics;

    if (!fixture_initialize(&fixture, 2)
        || !create_process(&fixture.processes, "translate", &pid)) {
        fixture_shutdown(&fixture);
        return fail("translation fixture setup");
    }
    if (virtual_memory_translate(&fixture.virtual_memory, pid, 0,
                                 &physical_address)
            != VM_RESULT_PAGE_NOT_RESIDENT
        || virtual_memory_access(&fixture.virtual_memory, pid, 8193,
                                 VM_ACCESS_READ, &physical_address)
               != VM_RESULT_OK
        || physical_address != 1
        || virtual_memory_translate(&fixture.virtual_memory, pid, 8193,
                                    &physical_address)
               != VM_RESULT_OK
        || physical_address != 1
        || virtual_memory_access(&fixture.virtual_memory, pid, 8194,
                                 VM_ACCESS_WRITE, &physical_address)
               != VM_RESULT_OK
        || physical_address != 2
        || virtual_memory_get_page_table_entry(&fixture.virtual_memory, pid,
                                               2, &entry)
               != VM_RESULT_OK
        || !entry.backed || !entry.present || entry.frame_index != 0
        || virtual_memory_get_address_space_info(&fixture.virtual_memory, pid,
                                                 &info)
               != VM_RESULT_OK
        || info.backed_pages != 1 || info.resident_pages != 1
        || virtual_memory_get_statistics(&fixture.virtual_memory, &statistics)
               != VM_RESULT_OK
        || statistics.accesses != 2 || statistics.hits != 1
        || statistics.page_faults != 1 || statistics.resident_pages != 1
        || statistics.free_frames != 1
        || virtual_memory_translate(&fixture.virtual_memory, pid,
                                    SHADOW_VM_ADDRESS_SPACE_BYTES,
                                    &physical_address)
               != VM_RESULT_ADDRESS_OUT_OF_RANGE
        || virtual_memory_access(&fixture.virtual_memory, 0, 0, VM_ACCESS_READ,
                                 &physical_address)
               != VM_RESULT_INVALID_PID
        || virtual_memory_access(&fixture.virtual_memory, UINT32_C(9999), 0,
                                 VM_ACCESS_READ, &physical_address)
               != VM_RESULT_PROCESS_NOT_FOUND
        || virtual_memory_check_integrity(&fixture.virtual_memory)
               != VM_RESULT_OK) {
        fixture_shutdown(&fixture);
        return fail("translation, page-table mapping, stats, and validation");
    }
    fixture_shutdown(&fixture);
    return 0;
}

static int run_live_replacement(VMReplacementPolicy policy,
                                uint16_t expected_nonresident_page)
{
    VMFixture fixture;
    ProcessId pid;
    uint32_t physical_address;
    VMPageTableEntry entry;

    if (!fixture_initialize(&fixture, 2)
        || !create_process(&fixture.processes, "replace", &pid)
        || virtual_memory_set_replacement_policy(&fixture.virtual_memory,
                                                 policy)
               != VM_RESULT_OK
        || virtual_memory_access(&fixture.virtual_memory, pid, 0,
                                 VM_ACCESS_READ, &physical_address)
               != VM_RESULT_OK
        || virtual_memory_access(&fixture.virtual_memory, pid,
                                 SHADOW_VM_PAGE_SIZE_BYTES,
                                 VM_ACCESS_READ, &physical_address)
               != VM_RESULT_OK
        || virtual_memory_access(&fixture.virtual_memory, pid, 0,
                                 VM_ACCESS_READ, &physical_address)
               != VM_RESULT_OK
        || virtual_memory_access(&fixture.virtual_memory, pid,
                                 2 * SHADOW_VM_PAGE_SIZE_BYTES,
                                 VM_ACCESS_READ, &physical_address)
               != VM_RESULT_OK
        || virtual_memory_get_page_table_entry(
               &fixture.virtual_memory, pid, expected_nonresident_page,
               &entry)
               != VM_RESULT_OK
        || entry.present
        || !entry.backed
        || entry.frame_index != 0
        || virtual_memory_check_integrity(&fixture.virtual_memory)
               != VM_RESULT_OK) {
        fixture_shutdown(&fixture);
        return 0;
    }
    fixture_shutdown(&fixture);
    return 1;
}

static int test_fifo_lru_and_optimal_trace(void)
{
    static const uint16_t references[] = {
        7, 0, 1, 2, 0, 3, 0, 4, 2, 3, 0, 3, 2
    };
    VMFixture fixture;
    ProcessId pid;
    VMTraceResult fifo;
    VMTraceResult lru;
    VMTraceResult optimal;
    VMStatistics before;
    VMStatistics after;
    VirtualMemoryManager snapshot;
    uint32_t physical_address;

    if (!run_live_replacement(VM_REPLACEMENT_FIFO, 0)
        || !run_live_replacement(VM_REPLACEMENT_LRU, 1)) {
        return fail("FIFO or LRU live victim selection");
    }
    if (!fixture_initialize(&fixture, 3)
        || !create_process(&fixture.processes, "trace", &pid)
        || virtual_memory_access(&fixture.virtual_memory, pid, 42,
                                 VM_ACCESS_READ, &physical_address)
               != VM_RESULT_OK
        || virtual_memory_get_statistics(&fixture.virtual_memory, &before)
               != VM_RESULT_OK) {
        fixture_shutdown(&fixture);
        return fail("trace fixture setup");
    }
    snapshot = fixture.virtual_memory;
    if (virtual_memory_simulate_trace(
            &fixture.virtual_memory, pid, references,
            sizeof(references) / sizeof(references[0]), VM_REPLACEMENT_FIFO,
            &fifo)
            != VM_RESULT_OK
        || virtual_memory_simulate_trace(
               &fixture.virtual_memory, pid, references,
               sizeof(references) / sizeof(references[0]), VM_REPLACEMENT_LRU,
               &lru)
               != VM_RESULT_OK
        || virtual_memory_simulate_trace(
               &fixture.virtual_memory, pid, references,
               sizeof(references) / sizeof(references[0]),
               VM_REPLACEMENT_OPTIMAL, &optimal)
               != VM_RESULT_OK
        || fifo.page_faults != 10 || fifo.hits != 3 || fifo.evictions != 7
        || lru.page_faults != 9 || lru.hits != 4 || lru.evictions != 6
        || fifo.final_frame_pages[0] != 0 || fifo.final_frame_pages[1] != 2
        || fifo.final_frame_pages[2] != 3
        || lru.final_frame_pages[0] != 0 || lru.final_frame_pages[1] != 3
        || lru.final_frame_pages[2] != 2
        || optimal.page_faults != 7 || optimal.hits != 6
        || optimal.evictions != 4 || optimal.final_frame_pages[0] != 2
        || optimal.final_frame_pages[1] != 0
        || optimal.final_frame_pages[2] != 3
        || memcmp(&snapshot, &fixture.virtual_memory, sizeof(snapshot)) != 0
        || virtual_memory_set_replacement_policy(&fixture.virtual_memory,
                                                 VM_REPLACEMENT_OPTIMAL)
               != VM_RESULT_OK
        || virtual_memory_access(&fixture.virtual_memory, pid, 42,
                                 VM_ACCESS_READ, &physical_address)
               != VM_RESULT_LOOKAHEAD_REQUIRED
        || virtual_memory_get_statistics(&fixture.virtual_memory, &after)
               != VM_RESULT_OK
        || before.accesses != after.accesses
        || before.page_faults != after.page_faults
        || virtual_memory_check_integrity(&fixture.virtual_memory)
               != VM_RESULT_OK) {
        fixture_shutdown(&fixture);
        return fail("isolated FIFO/LRU/Optimal traces and live Optimal guard");
    }
    fixture_shutdown(&fixture);
    return 0;
}

static int test_process_lifecycle_cleanup_and_creation_atomicity(void)
{
    VMFixture fixture;
    ProcessId pid;
    ProcessId new_pid;
    uint32_t physical_address;
    VMStatistics statistics;
    uint64_t contiguous_start;
    ProcessId saved_frame_owner;
    size_t index;
    char name[SHADOW_PROCESS_NAME_CAPACITY];

    if (!fixture_initialize(&fixture, 2)
        || !create_process(&fixture.processes, "cleanup", &pid)
        || memory_manager_allocate(&fixture.memory, &fixture.processes, pid,
                                   100, &contiguous_start)
               != MEMORY_RESULT_OK
        || virtual_memory_access(&fixture.virtual_memory, pid, 0,
                                 VM_ACCESS_READ, &physical_address)
               != VM_RESULT_OK
        || virtual_memory_access(&fixture.virtual_memory, pid,
                                 SHADOW_VM_PAGE_SIZE_BYTES,
                                 VM_ACCESS_READ, &physical_address)
               != VM_RESULT_OK
        || virtual_memory_access(&fixture.virtual_memory, pid,
                                 2 * SHADOW_VM_PAGE_SIZE_BYTES,
                                 VM_ACCESS_READ, &physical_address)
               != VM_RESULT_OK) {
        fixture_shutdown(&fixture);
        return fail("termination cleanup fixture setup");
    }
    saved_frame_owner = fixture.virtual_memory.frames[0].pid;
    fixture.virtual_memory.frames[0].pid = pid + 100;
    if (process_manager_terminate(&fixture.processes, pid, 3, "blocked")
            != PROCESS_RESULT_LIFECYCLE_CLEANUP_FAILED
        || process_manager_find(&fixture.processes, pid)->state
               != PROCESS_STATE_READY
        || memory_manager_find_allocation(&fixture.memory, pid) == NULL) {
        fixture_shutdown(&fixture);
        return fail("cleanup preflight leaves process and both allocators intact");
    }
    fixture.virtual_memory.frames[0].pid = saved_frame_owner;
    if (process_manager_terminate(&fixture.processes, pid, 3, "test exit")
            != PROCESS_RESULT_OK
        || memory_manager_find_allocation(&fixture.memory, pid) != NULL
        || virtual_memory_get_statistics(&fixture.virtual_memory, &statistics)
               != VM_RESULT_OK
        || statistics.address_spaces != 0 || statistics.resident_pages != 0
        || statistics.free_frames != 2
        || virtual_memory_check_integrity(&fixture.virtual_memory)
               != VM_RESULT_OK
        || process_manager_terminate(&fixture.processes, pid, 0, "again")
               != PROCESS_RESULT_ALREADY_TERMINATED
        || process_manager_find(&fixture.processes, pid) == NULL) {
        fixture_shutdown(&fixture);
        return fail("termination releases resident, backed, and contiguous state");
    }
    if (virtual_memory_access(&fixture.virtual_memory, pid, 0, VM_ACCESS_READ,
                              &physical_address)
        != VM_RESULT_PROCESS_TERMINATED) {
        fixture_shutdown(&fixture);
        return fail("terminated process cannot access a released address space");
    }

    for (index = 1; index <= SHADOW_PROCESS_CAPACITY; index++) {
        (void)snprintf(name, sizeof(name), "full%u", (unsigned)index);
        if (!create_process(&fixture.processes, name, &new_pid)) {
            fixture_shutdown(&fixture);
            return fail("fill lifecycle-managed process/address-space tables");
        }
    }
    {
        uint64_t next_pid = fixture.processes.next_pid;
        if (process_manager_create(&fixture.processes, "full", 5, 10, 128,
                                   &new_pid)
                != PROCESS_RESULT_TABLE_FULL
            || fixture.processes.next_pid != next_pid
            || virtual_memory_get_statistics(&fixture.virtual_memory,
                                             &statistics)
                   != VM_RESULT_OK
            || statistics.address_spaces != SHADOW_PROCESS_CAPACITY) {
            fixture_shutdown(&fixture);
            return fail("capacity rejection precedes address-space creation");
        }
    }
    fixture_shutdown(&fixture);

    if (!fixture_initialize(&fixture, 2)) {
        fixture_shutdown(&fixture);
        return fail("PID atomicity fixture setup");
    }
    fixture.processes.next_pid = (uint64_t)UINT32_MAX + 1;
    if (process_manager_create(&fixture.processes, "pidfull", 5, 10, 128,
                               &new_pid)
            != PROCESS_RESULT_PID_EXHAUSTED
        || fixture.processes.next_pid != (uint64_t)UINT32_MAX + 1
        || virtual_memory_get_statistics(&fixture.virtual_memory, &statistics)
               != VM_RESULT_OK
        || statistics.address_spaces != 0) {
        fixture_shutdown(&fixture);
        return fail("PID exhaustion does not prepare an address space");
    }
    fixture_shutdown(&fixture);

    {
        ProcessManager processes = {0};
        MemoryManager memory = {0};
        VirtualMemoryManager vm = {0};
        RollbackProbe probe;
        if (process_manager_initialize(&processes) != PROCESS_RESULT_OK
            || memory_manager_initialize_with_capacity(&memory, 512)
                   != MEMORY_RESULT_OK
            || virtual_memory_manager_initialize_with_frames(&vm, &processes,
                                                              1)
                   != VM_RESULT_OK) {
            process_manager_shutdown(&processes);
            memory_manager_shutdown(&memory);
            virtual_memory_manager_shutdown(&vm);
            return fail("post-prepare rollback fixture setup");
        }
        probe.processes = &processes;
        probe.virtual_memory = &vm;
        probe.rollback_calls = 0;
        if (process_manager_set_lifecycle_hooks_ex(
                &processes, &probe, prepare_then_change_reservation,
                commit_nothing, rollback_prepared_address_space,
                cleanup_nothing, can_reclaim_anything)
                != PROCESS_RESULT_OK
            || process_manager_create(&processes, "rollback", 5, 10, 128,
                                      &new_pid)
                   != PROCESS_RESULT_LIFECYCLE_SETUP_FAILED
            || processes.next_pid != 1 || probe.rollback_calls != 1
            || process_manager_find(&processes, 1) != NULL
            || virtual_memory_get_statistics(&vm, &statistics) != VM_RESULT_OK
            || statistics.address_spaces != 0
            || process_manager_set_lifecycle_hooks_ex(
                   &processes, &probe, NULL, NULL, NULL, NULL, NULL)
                   != PROCESS_RESULT_OK) {
            process_manager_shutdown(&processes);
            memory_manager_shutdown(&memory);
            virtual_memory_manager_shutdown(&vm);
            return fail("post-prepare failure rolls back reservation and PID");
        }
        process_manager_shutdown(&processes);
        memory_manager_shutdown(&memory);
        virtual_memory_manager_shutdown(&vm);
    }
    {
        ProcessManager processes = {0};
        MemoryManager memory = {0};
        VirtualMemoryManager vm = {0};
        RollbackProbe probe;
        if (process_manager_initialize(&processes) != PROCESS_RESULT_OK
            || memory_manager_initialize_with_capacity(&memory, 512)
                   != MEMORY_RESULT_OK
            || virtual_memory_manager_initialize_with_frames(&vm, &processes,
                                                              1)
                   != VM_RESULT_OK) {
            process_manager_shutdown(&processes);
            memory_manager_shutdown(&memory);
            virtual_memory_manager_shutdown(&vm);
            return fail("post-PCB rollback fixture setup");
        }
        probe.processes = &processes;
        probe.virtual_memory = &vm;
        probe.rollback_calls = 0;
        if (process_manager_set_lifecycle_hooks_ex(
                &processes, &probe, prepare_address_space, commit_failure,
                rollback_prepared_address_space, cleanup_nothing,
                can_reclaim_anything)
                != PROCESS_RESULT_OK
            || process_manager_create(&processes, "commitfail", 5, 10, 128,
                                      &new_pid)
                   != PROCESS_RESULT_LIFECYCLE_SETUP_FAILED
            || processes.next_pid != 1 || probe.rollback_calls != 1
            || process_manager_find(&processes, 1) != NULL
            || virtual_memory_get_statistics(&vm, &statistics) != VM_RESULT_OK
            || statistics.address_spaces != 0
            || process_manager_set_lifecycle_hooks_ex(
                   &processes, &probe, NULL, NULL, NULL, NULL, NULL)
                   != PROCESS_RESULT_OK) {
            process_manager_shutdown(&processes);
            memory_manager_shutdown(&memory);
            virtual_memory_manager_shutdown(&vm);
            return fail("failed commit rolls back PCB, PID, and address space");
        }
        process_manager_shutdown(&processes);
        memory_manager_shutdown(&memory);
        virtual_memory_manager_shutdown(&vm);
    }
    return 0;
}

static int test_lifecycle_hook_binding_and_standalone_mode(void)
{
    VMFixture fixture;
    ProcessId pid;

    if (!fixture_initialize(&fixture, 2)
        || fixture.processes.lifecycle_context != &fixture.lifecycle
        || fixture.processes.creation_prepare == NULL
        || fixture.processes.creation_commit == NULL
        || fixture.processes.creation_rollback == NULL
        || fixture.processes.termination_cleanup == NULL
        || fixture.processes.can_reclaim_terminated == NULL) {
        fixture_shutdown(&fixture);
        return fail("coordinator binds process create, cleanup, and reclaim hooks");
    }
    process_lifecycle_shutdown(&fixture.lifecycle);
    if (fixture.processes.lifecycle_context != NULL
        || fixture.processes.creation_prepare != NULL
        || fixture.processes.creation_commit != NULL
        || fixture.processes.creation_rollback != NULL
        || fixture.processes.termination_cleanup != NULL
        || fixture.processes.can_reclaim_terminated != NULL
        || process_manager_create(&fixture.processes, "standalone", 5, 10,
                                  128, &pid)
               != PROCESS_RESULT_OK
        || virtual_memory_check_integrity(&fixture.virtual_memory)
               != VM_RESULT_OK) {
        fixture_shutdown(&fixture);
        return fail("shutdown detaches hooks and preserves standalone manager");
    }
    fixture_shutdown(&fixture);
    return 0;
}

int main(void)
{
    if (test_translation_tables_and_validation() != 0
        || test_fifo_lru_and_optimal_trace() != 0
        || test_process_lifecycle_cleanup_and_creation_atomicity() != 0
        || test_lifecycle_hook_binding_and_standalone_mode() != 0) {
        return 1;
    }
    puts("Virtual-memory tests passed.");
    return 0;
}
