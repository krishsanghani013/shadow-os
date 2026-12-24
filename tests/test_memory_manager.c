#include <stdio.h>
#include <string.h>

#include "memory_manager.h"

static int fail(const char *message)
{
    fprintf(stderr, "Memory manager test failed: %s\n", message);
    return 1;
}

static int create_processes(ProcessManager *manager, size_t count,
                            ProcessId *pids)
{
    size_t index;

    for (index = 0; index < count; index++) {
        char name[SHADOW_PROCESS_NAME_CAPACITY];
        (void)snprintf(name, sizeof(name), "mem%u", (unsigned)index);
        if (process_manager_create(manager, name, 5, 10, 128, &pids[index])
            != PROCESS_RESULT_OK) {
            return 0;
        }
    }
    return 1;
}

static int verify_layout(const MemoryManager *manager)
{
    MemoryStatistics statistics;
    uint64_t expected_start = 0;
    uint64_t allocated_kb = 0;
    uint64_t free_kb = 0;
    size_t allocated_count = 0;
    size_t index;

    if (memory_manager_check_integrity(manager) != MEMORY_RESULT_OK
        || memory_manager_get_statistics(manager, &statistics)
               != MEMORY_RESULT_OK) {
        return 0;
    }
    for (index = 0; index < memory_manager_region_count(manager); index++) {
        MemoryRegion region;
        if (memory_manager_region_at(manager, index, &region)
                != MEMORY_RESULT_OK
            || region.start_kb != expected_start || region.size_kb == 0
            || region.start_kb > UINT64_MAX - region.size_kb) {
            return 0;
        }
        expected_start += region.size_kb;
        if (region.is_allocated) {
            if (region.pid == 0) {
                return 0;
            }
            allocated_kb += region.size_kb;
            allocated_count++;
        } else {
            if (region.pid != 0) {
                return 0;
            }
            free_kb += region.size_kb;
        }
    }
    return expected_start == statistics.total_memory_kb
        && allocated_kb == statistics.allocated_memory_kb
        && free_kb == statistics.free_memory_kb
        && allocated_kb + free_kb == statistics.total_memory_kb
        && allocated_count == statistics.active_allocations;
}

static int allocate_at(MemoryManager *memory,
                       const ProcessManager *processes,
                       ProcessId pid,
                       uint64_t size_kb,
                       uint64_t expected_start)
{
    uint64_t start_kb = UINT64_MAX;
    return memory_manager_allocate(memory, processes, pid, size_kb, &start_kb)
            == MEMORY_RESULT_OK
        && start_kb == expected_start;
}

static int test_initialization_and_statistics(void)
{
    MemoryManager memory = {0};
    MemoryStatistics statistics;

    if (memory_manager_initialize(&memory) != MEMORY_RESULT_OK
        || memory_manager_get_statistics(&memory, &statistics)
               != MEMORY_RESULT_OK
        || statistics.total_memory_kb != UINT64_C(1048576)
        || statistics.allocated_memory_kb != 0
        || statistics.free_memory_kb != UINT64_C(1048576)
        || statistics.active_allocations != 0
        || statistics.free_block_count != 1
        || statistics.largest_free_block_kb != UINT64_C(1048576)
        || statistics.smallest_free_block_kb != UINT64_C(1048576)
        || statistics.external_fragmentation_percent != 0.0
        || memory_manager_initialize(&memory)
               != MEMORY_RESULT_ALREADY_INITIALIZED
        || !verify_layout(&memory)) {
        memory_manager_shutdown(&memory);
        return fail("default capacity, initial stats, and repeated init");
    }
    memory_manager_shutdown(&memory);
    memory_manager_shutdown(&memory);
    if (memory_manager_initialize_with_capacity(&memory, 256)
            != MEMORY_RESULT_OK
        || memory_manager_get_statistics(&memory, &statistics)
               != MEMORY_RESULT_OK
        || statistics.total_memory_kb != 256
        || statistics.free_memory_kb != 256
        || memory_manager_initialize_with_capacity(&memory, 0)
               != MEMORY_RESULT_ALREADY_INITIALIZED) {
        memory_manager_shutdown(&memory);
        return fail("shutdown is repeatable and reinitialization resets state");
    }
    memory_manager_shutdown(&memory);
    if (memory_manager_initialize_with_capacity(&memory, 0)
        != MEMORY_RESULT_INVALID_SIZE) {
        return fail("zero physical capacity is rejected");
    }
    return 0;
}

static int test_fit_strategies_and_lookup(void)
{
    MemoryManager memory = {0};
    ProcessManager processes = {0};
    ProcessId pids[9];
    static const uint64_t sizes[] = {100, 300, 100, 200, 100, 400};
    static const uint64_t starts[] = {0, 100, 400, 500, 700, 800};
    size_t index;
    const MemoryAllocation *allocation;
    MemoryStatistics statistics;

    if (process_manager_initialize(&processes) != PROCESS_RESULT_OK
        || !create_processes(&processes, 9, pids)
        || memory_manager_initialize_with_capacity(&memory, 1200)
               != MEMORY_RESULT_OK) {
        process_manager_shutdown(&processes);
        memory_manager_shutdown(&memory);
        return fail("fit-strategy test setup");
    }
    for (index = 0; index < 6; index++) {
        if (!allocate_at(&memory, &processes, pids[index], sizes[index],
                         starts[index])) {
            process_manager_shutdown(&processes);
            memory_manager_shutdown(&memory);
            return fail("initial contiguous layout for fit strategies");
        }
    }
    if (memory_manager_free(&memory, pids[1]) != MEMORY_RESULT_OK
        || memory_manager_free(&memory, pids[3]) != MEMORY_RESULT_OK
        || memory_manager_free(&memory, pids[5]) != MEMORY_RESULT_OK
        || memory_manager_get_statistics(&memory, &statistics)
               != MEMORY_RESULT_OK
        || statistics.allocated_memory_kb != 300
        || statistics.free_memory_kb != 900
        || statistics.free_block_count != 3
        || statistics.largest_free_block_kb != 400
        || statistics.smallest_free_block_kb != 200
        || statistics.external_fragmentation_percent < 55.55
        || statistics.external_fragmentation_percent > 55.56
        || !verify_layout(&memory)) {
        process_manager_shutdown(&processes);
        memory_manager_shutdown(&memory);
        return fail("free-hole stats and external fragmentation formula");
    }

    if (memory_manager_set_strategy(&memory, MEMORY_STRATEGY_FIRST_FIT)
            != MEMORY_RESULT_OK
        || !allocate_at(&memory, &processes, pids[6], 150, 100)) {
        process_manager_shutdown(&processes);
        memory_manager_shutdown(&memory);
        return fail("first fit selects the first sufficient hole");
    }
    allocation = memory_manager_find_allocation(&memory, pids[6]);
    if (allocation == NULL || allocation->start_kb != 100
        || allocation->size_kb != 150
        || memory_manager_free(&memory, pids[6]) != MEMORY_RESULT_OK
        || !allocate_at(&memory, &processes, pids[6], 150, 100)
        || memory_manager_free(&memory, pids[6]) != MEMORY_RESULT_OK) {
        process_manager_shutdown(&processes);
        memory_manager_shutdown(&memory);
        return fail("allocation lookup and deterministic repeated placement");
    }

    if (memory_manager_set_strategy(&memory, MEMORY_STRATEGY_BEST_FIT)
            != MEMORY_RESULT_OK
        || !allocate_at(&memory, &processes, pids[7], 150, 500)
        || memory_manager_free(&memory, pids[7]) != MEMORY_RESULT_OK
        || memory_manager_set_strategy(&memory, MEMORY_STRATEGY_WORST_FIT)
               != MEMORY_RESULT_OK
        || !allocate_at(&memory, &processes, pids[8], 150, 800)
        || !verify_layout(&memory)) {
        process_manager_shutdown(&processes);
        memory_manager_shutdown(&memory);
        return fail("best-fit and worst-fit hole selection");
    }
    process_manager_shutdown(&processes);
    memory_manager_shutdown(&memory);
    return 0;
}

static int test_free_coalescing_and_full_restoration(void)
{
    MemoryManager memory = {0};
    ProcessManager processes = {0};
    ProcessId pids[6];
    MemoryStatistics statistics;
    size_t index;

    if (process_manager_initialize(&processes) != PROCESS_RESULT_OK
        || !create_processes(&processes, 6, pids)
        || memory_manager_initialize_with_capacity(&memory, 1000)
               != MEMORY_RESULT_OK) {
        process_manager_shutdown(&processes);
        memory_manager_shutdown(&memory);
        return fail("coalescing test setup");
    }
    for (index = 0; index < 5; index++) {
        if (!allocate_at(&memory, &processes, pids[index], 100,
                         (uint64_t)index * 100)) {
            process_manager_shutdown(&processes);
            memory_manager_shutdown(&memory);
            return fail("contiguous block placement");
        }
    }

    if (memory_manager_free(&memory, pids[1]) != MEMORY_RESULT_OK
        || !verify_layout(&memory)
        || memory_manager_free(&memory, pids[3]) != MEMORY_RESULT_OK
        || memory_manager_get_statistics(&memory, &statistics)
               != MEMORY_RESULT_OK
        || statistics.free_block_count != 3
        || memory_manager_free(&memory, pids[2]) != MEMORY_RESULT_OK
        || memory_manager_get_statistics(&memory, &statistics)
               != MEMORY_RESULT_OK
        || statistics.free_block_count != 2
        || memory_manager_free_block_at(&memory, 0)->start_kb != 100
        || memory_manager_free_block_at(&memory, 0)->size_kb != 300
        || !verify_layout(&memory)) {
        process_manager_shutdown(&processes);
        memory_manager_shutdown(&memory);
        return fail("two-sided coalescing of three adjacent regions");
    }
    if (memory_manager_free(&memory, pids[0]) != MEMORY_RESULT_OK
        || memory_manager_free(&memory, pids[4]) != MEMORY_RESULT_OK
        || memory_manager_get_statistics(&memory, &statistics)
               != MEMORY_RESULT_OK
        || statistics.allocated_memory_kb != 0
        || statistics.free_memory_kb != 1000
        || statistics.free_block_count != 1
        || statistics.largest_free_block_kb != 1000
        || statistics.external_fragmentation_percent != 0.0
        || !verify_layout(&memory)) {
        process_manager_shutdown(&processes);
        memory_manager_shutdown(&memory);
        return fail("full free-memory restoration");
    }
    if (!allocate_at(&memory, &processes, pids[5], 1000, 0)
        || memory_manager_get_statistics(&memory, &statistics)
               != MEMORY_RESULT_OK
        || statistics.allocated_memory_kb != 1000
        || statistics.free_memory_kb != 0
        || statistics.free_block_count != 0
        || statistics.largest_free_block_kb != 0
        || statistics.smallest_free_block_kb != 0
        || statistics.external_fragmentation_percent != 0.0
        || !verify_layout(&memory)
        || memory_manager_free(&memory, pids[5]) != MEMORY_RESULT_OK
        || !verify_layout(&memory)) {
        process_manager_shutdown(&processes);
        memory_manager_shutdown(&memory);
        return fail("zero-free-memory stats and release after full allocation");
    }
    process_manager_shutdown(&processes);
    memory_manager_shutdown(&memory);
    return 0;
}

static int test_fragmentation_and_failed_allocation_atomicity(void)
{
    MemoryManager memory = {0};
    ProcessManager processes = {0};
    ProcessId pids[6];
    MemoryStatistics before;
    MemoryStatistics after;
    static const uint64_t sizes[] = {200, 100, 300, 100, 100};
    size_t index;

    if (process_manager_initialize(&processes) != PROCESS_RESULT_OK
        || !create_processes(&processes, 6, pids)
        || memory_manager_initialize_with_capacity(&memory, 1000)
               != MEMORY_RESULT_OK) {
        process_manager_shutdown(&processes);
        memory_manager_shutdown(&memory);
        return fail("fragmentation test setup");
    }
    for (index = 0; index < 5; index++) {
        if (memory_manager_allocate(&memory, &processes, pids[index],
                                    sizes[index], &(uint64_t){0})
            != MEMORY_RESULT_OK) {
            process_manager_shutdown(&processes);
            memory_manager_shutdown(&memory);
            return fail("fragmentation layout allocation");
        }
    }
    if (memory_manager_free(&memory, pids[1]) != MEMORY_RESULT_OK
        || memory_manager_free(&memory, pids[3]) != MEMORY_RESULT_OK
        || memory_manager_get_statistics(&memory, &before)
               != MEMORY_RESULT_OK
        || before.free_memory_kb != 400
        || before.largest_free_block_kb != 200
        || before.smallest_free_block_kb != 100
        || before.external_fragmentation_percent != 50.0
        || memory_manager_allocate(&memory, &processes, pids[5], 250,
                                   &(uint64_t){0})
               != MEMORY_RESULT_INSUFFICIENT_MEMORY
        || memory_manager_get_statistics(&memory, &after)
               != MEMORY_RESULT_OK
        || before.allocated_memory_kb != after.allocated_memory_kb
        || before.free_memory_kb != after.free_memory_kb
        || before.free_block_count != after.free_block_count
        || memory_manager_find_allocation(&memory, pids[5]) != NULL
        || !verify_layout(&memory)) {
        process_manager_shutdown(&processes);
        memory_manager_shutdown(&memory);
        return fail("fragmentation and allocation failure without mutation");
    }
    process_manager_shutdown(&processes);
    memory_manager_shutdown(&memory);
    return 0;
}

static int test_validation_lifecycle_and_table_capacity(void)
{
    MemoryManager memory = {0};
    ProcessManager processes = {0};
    ProcessId pids[4];
    const ProcessControlBlock *process;
    const MemoryAllocation *allocation;
    uint64_t start_kb = 999;
    MemoryAllocationStrategy strategy;
    MemoryStatistics before;
    MemoryStatistics after;

    if (process_manager_initialize(&processes) != PROCESS_RESULT_OK
        || !create_processes(&processes, 4, pids)
        || memory_manager_initialize_with_capacity(&memory, 512)
               != MEMORY_RESULT_OK) {
        process_manager_shutdown(&processes);
        memory_manager_shutdown(&memory);
        return fail("validation test setup");
    }
    if (process_manager_terminate(&processes, pids[2], 0, "test")
            != PROCESS_RESULT_OK
        || memory_manager_allocate(&memory, &processes, 0, 10, &start_kb)
               != MEMORY_RESULT_INVALID_PID
        || memory_manager_allocate(&memory, &processes, 9999, 10, &start_kb)
               != MEMORY_RESULT_PROCESS_NOT_FOUND
        || memory_manager_allocate(&memory, &processes, pids[2], 10, &start_kb)
               != MEMORY_RESULT_PROCESS_TERMINATED
        || memory_manager_allocate(&memory, &processes, pids[0], 0, &start_kb)
               != MEMORY_RESULT_INVALID_SIZE
        || memory_manager_allocate(&memory, &processes, pids[0], 513,
                                   &start_kb)
               != MEMORY_RESULT_INVALID_SIZE
        || memory_manager_free(&memory, 0) != MEMORY_RESULT_INVALID_PID
        || memory_manager_free(&memory, pids[0])
               != MEMORY_RESULT_ALLOCATION_NOT_FOUND
        || memory_manager_set_strategy(&memory,
                                       (MemoryAllocationStrategy)99)
               != MEMORY_RESULT_INVALID_STRATEGY
        || memory_manager_get_strategy(&memory, &strategy)
               != MEMORY_RESULT_OK
        || strategy != MEMORY_STRATEGY_FIRST_FIT
        || !verify_layout(&memory)) {
        process_manager_shutdown(&processes);
        memory_manager_shutdown(&memory);
        return fail("PID, process state, size, free, and strategy validation");
    }

    process = process_manager_find(&processes, pids[0]);
    if (process == NULL || process->memory_requirement_kb != 128
        || memory_manager_allocate(&memory, &processes, pids[0], 32,
                                   &start_kb) != MEMORY_RESULT_OK
        || memory_manager_allocate(&memory, &processes, pids[0], 8, &start_kb)
               != MEMORY_RESULT_DUPLICATE_ALLOCATION
        || memory_manager_get_statistics(&memory, &before)
               != MEMORY_RESULT_OK
        || before.allocated_memory_kb != 32) {
        process_manager_shutdown(&processes);
        memory_manager_shutdown(&memory);
        return fail("explicit allocation does not overwrite PCB memory request");
    }
    if (process_manager_suspend(&processes, pids[0]) != PROCESS_RESULT_OK
        || memory_manager_find_allocation(&memory, pids[0]) == NULL
        || process_manager_resume(&processes, pids[0]) != PROCESS_RESULT_OK
        || memory_manager_find_allocation(&memory, pids[0]) == NULL
        || memory_manager_free(&memory, pids[0]) != MEMORY_RESULT_OK
        || memory_manager_free(&memory, pids[0])
               != MEMORY_RESULT_ALLOCATION_NOT_FOUND
        || memory_manager_get_statistics(&memory, &after)
               != MEMORY_RESULT_OK
        || after.allocated_memory_kb != 0
        || !verify_layout(&memory)) {
        process_manager_shutdown(&processes);
        memory_manager_shutdown(&memory);
        return fail("suspend/resume preserve allocation and free is single-use");
    }
    allocation = memory_manager_allocation_at(&memory, 0);
    if (allocation != NULL) {
        process_manager_shutdown(&processes);
        memory_manager_shutdown(&memory);
        return fail("freed allocation is removed from inspection table");
    }
    process_manager_shutdown(&processes);
    memory_manager_shutdown(&memory);

    {
        MemoryManager limited = {0};
        ProcessManager limited_processes = {0};
        ProcessId limited_pids[3];
        if (process_manager_initialize(&limited_processes)
                != PROCESS_RESULT_OK
            || !create_processes(&limited_processes, 3, limited_pids)
            || memory_manager_initialize_with_limits(&limited, 64, 2)
                   != MEMORY_RESULT_OK
            || memory_manager_allocate(&limited, &limited_processes,
                                       limited_pids[0], 1, &start_kb)
                   != MEMORY_RESULT_OK
            || memory_manager_allocate(&limited, &limited_processes,
                                       limited_pids[1], 1, &start_kb)
                   != MEMORY_RESULT_OK
            || memory_manager_get_statistics(&limited, &before)
                   != MEMORY_RESULT_OK
            || memory_manager_allocate(&limited, &limited_processes,
                                       limited_pids[2], 1, &start_kb)
                   != MEMORY_RESULT_ALLOCATION_TABLE_FULL
            || memory_manager_get_statistics(&limited, &after)
                   != MEMORY_RESULT_OK
            || after.allocated_memory_kb != before.allocated_memory_kb
            || after.free_memory_kb != before.free_memory_kb
            || memory_manager_find_allocation(&limited, limited_pids[2])
                   != NULL
            || !verify_layout(&limited)) {
            process_manager_shutdown(&limited_processes);
            memory_manager_shutdown(&limited);
            return fail("allocation table capacity failure is atomic");
        }
        process_manager_shutdown(&limited_processes);
        memory_manager_shutdown(&limited);
    }
    return 0;
}

int main(void)
{
    if (test_initialization_and_statistics() != 0
        || test_fit_strategies_and_lookup() != 0
        || test_free_coalescing_and_full_restoration() != 0
        || test_fragmentation_and_failed_allocation_atomicity() != 0
        || test_validation_lifecycle_and_table_capacity() != 0) {
        return 1;
    }
    puts("Memory manager tests passed.");
    return 0;
}
