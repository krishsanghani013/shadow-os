#include <limits.h>
#include <string.h>

#include "memory_manager.h"

#define MEMORY_MANAGER_INITIALIZED UINT32_C(0x4D454D31)

static int manager_is_initialized(const MemoryManager *manager)
{
    return manager != NULL
        && manager->initialized == MEMORY_MANAGER_INITIALIZED;
}

static int strategy_is_valid(MemoryAllocationStrategy strategy)
{
    return strategy >= MEMORY_STRATEGY_FIRST_FIT
        && strategy <= MEMORY_STRATEGY_WORST_FIT;
}

static size_t find_allocation_index(const MemoryManager *manager,
                                   ProcessId pid)
{
    size_t index;

    for (index = 0; index < manager->allocation_count; index++) {
        if (manager->allocations[index].pid == pid) {
            return index;
        }
    }
    return manager->allocation_count;
}

MemoryResult memory_manager_initialize_with_capacity(MemoryManager *manager,
                                                     uint64_t capacity_kb)
{
    return memory_manager_initialize_with_limits(
        manager, capacity_kb, SHADOW_MEMORY_MAX_ALLOCATIONS);
}

MemoryResult memory_manager_initialize_with_limits(MemoryManager *manager,
                                                   uint64_t capacity_kb,
                                                   size_t allocation_limit)
{
    if (manager == NULL) {
        return MEMORY_RESULT_INVALID_ARGUMENT;
    }
    if (manager->initialized == MEMORY_MANAGER_INITIALIZED) {
        return MEMORY_RESULT_ALREADY_INITIALIZED;
    }
    if (capacity_kb == 0) {
        return MEMORY_RESULT_INVALID_SIZE;
    }
    if (allocation_limit == 0
        || allocation_limit > SHADOW_MEMORY_MAX_ALLOCATIONS) {
        return MEMORY_RESULT_INVALID_ARGUMENT;
    }

    memset(manager, 0, sizeof(*manager));
    manager->initialized = MEMORY_MANAGER_INITIALIZED;
    manager->total_memory_kb = capacity_kb;
    manager->strategy = MEMORY_STRATEGY_FIRST_FIT;
    manager->allocation_limit = allocation_limit;
    manager->free_block_count = 1;
    manager->free_blocks[0].start_kb = 0;
    manager->free_blocks[0].size_kb = capacity_kb;
    return MEMORY_RESULT_OK;
}

MemoryResult memory_manager_initialize(MemoryManager *manager)
{
    return memory_manager_initialize_with_capacity(
        manager, SHADOW_MEMORY_DEFAULT_CAPACITY_KB);
}

void memory_manager_shutdown(MemoryManager *manager)
{
    if (manager != NULL) {
        memset(manager, 0, sizeof(*manager));
    }
}

const char *memory_strategy_name(MemoryAllocationStrategy strategy)
{
    switch (strategy) {
    case MEMORY_STRATEGY_FIRST_FIT:
        return "First Fit";
    case MEMORY_STRATEGY_BEST_FIT:
        return "Best Fit";
    case MEMORY_STRATEGY_WORST_FIT:
        return "Worst Fit";
    default:
        return "Unknown";
    }
}

const char *memory_result_name(MemoryResult result)
{
    switch (result) {
    case MEMORY_RESULT_OK:
        return "success";
    case MEMORY_RESULT_INVALID_ARGUMENT:
        return "invalid memory-manager argument";
    case MEMORY_RESULT_NOT_INITIALIZED:
        return "memory manager is not initialized";
    case MEMORY_RESULT_ALREADY_INITIALIZED:
        return "memory manager is already initialized";
    case MEMORY_RESULT_INVALID_PID:
        return "PID must be a positive 32-bit integer";
    case MEMORY_RESULT_PROCESS_NOT_FOUND:
        return "process ID was not found";
    case MEMORY_RESULT_PROCESS_TERMINATED:
        return "terminated processes cannot receive memory allocations";
    case MEMORY_RESULT_INVALID_SIZE:
        return "memory size must be positive and within capacity";
    case MEMORY_RESULT_DUPLICATE_ALLOCATION:
        return "process already has an active memory allocation";
    case MEMORY_RESULT_ALLOCATION_TABLE_FULL:
        return "memory allocation table is full";
    case MEMORY_RESULT_INSUFFICIENT_MEMORY:
        return "no contiguous free block can satisfy the request";
    case MEMORY_RESULT_ALLOCATION_NOT_FOUND:
        return "process has no active memory allocation";
    case MEMORY_RESULT_INVALID_STRATEGY:
        return "invalid allocation strategy";
    case MEMORY_RESULT_FREE_BLOCK_TABLE_FULL:
        return "free-block table is full";
    case MEMORY_RESULT_OVERFLOW:
        return "memory address arithmetic overflow";
    case MEMORY_RESULT_CORRUPT:
        return "memory map integrity check failed";
    default:
        return "unknown memory-manager error";
    }
}

MemoryResult memory_manager_get_strategy(
    const MemoryManager *manager,
    MemoryAllocationStrategy *strategy)
{
    if (manager == NULL || strategy == NULL) {
        return MEMORY_RESULT_INVALID_ARGUMENT;
    }
    if (!manager_is_initialized(manager)) {
        return MEMORY_RESULT_NOT_INITIALIZED;
    }
    *strategy = manager->strategy;
    return MEMORY_RESULT_OK;
}

MemoryResult memory_manager_set_strategy(MemoryManager *manager,
                                         MemoryAllocationStrategy strategy)
{
    if (manager == NULL) {
        return MEMORY_RESULT_INVALID_ARGUMENT;
    }
    if (!manager_is_initialized(manager)) {
        return MEMORY_RESULT_NOT_INITIALIZED;
    }
    if (!strategy_is_valid(strategy)) {
        return MEMORY_RESULT_INVALID_STRATEGY;
    }
    manager->strategy = strategy;
    return MEMORY_RESULT_OK;
}

const MemoryAllocation *memory_manager_find_allocation(
    const MemoryManager *manager, ProcessId pid)
{
    size_t index;

    if (!manager_is_initialized(manager) || pid == 0) {
        return NULL;
    }
    index = find_allocation_index(manager, pid);
    return index == manager->allocation_count
        ? NULL
        : &manager->allocations[index];
}

const MemoryAllocation *memory_manager_allocation_at(
    const MemoryManager *manager, size_t index)
{
    if (!manager_is_initialized(manager) || index >= manager->allocation_count) {
        return NULL;
    }
    return &manager->allocations[index];
}

const MemoryFreeBlock *memory_manager_free_block_at(
    const MemoryManager *manager, size_t index)
{
    if (!manager_is_initialized(manager) || index >= manager->free_block_count) {
        return NULL;
    }
    return &manager->free_blocks[index];
}

size_t memory_manager_region_count(const MemoryManager *manager)
{
    if (!manager_is_initialized(manager)) {
        return 0;
    }
    return manager->allocation_count + manager->free_block_count;
}

MemoryResult memory_manager_region_at(const MemoryManager *manager,
                                      size_t index,
                                      MemoryRegion *region)
{
    uint64_t previous_start = 0;
    int has_previous = 0;
    size_t region_count;
    size_t ordinal;

    if (manager == NULL || region == NULL) {
        return MEMORY_RESULT_INVALID_ARGUMENT;
    }
    if (!manager_is_initialized(manager)) {
        return MEMORY_RESULT_NOT_INITIALIZED;
    }
    region_count = memory_manager_region_count(manager);
    if (index >= region_count) {
        return MEMORY_RESULT_INVALID_ARGUMENT;
    }

    for (ordinal = 0; ordinal <= index; ordinal++) {
        MemoryRegion selected;
        uint64_t selected_start = UINT64_MAX;
        size_t item;
        int found = 0;

        for (item = 0; item < manager->allocation_count; item++) {
            const MemoryAllocation *allocation = &manager->allocations[item];
            if ((!has_previous || allocation->start_kb > previous_start)
                && allocation->start_kb < selected_start) {
                selected.pid = allocation->pid;
                selected.start_kb = allocation->start_kb;
                selected.size_kb = allocation->size_kb;
                selected.is_allocated = 1;
                selected_start = allocation->start_kb;
                found = 1;
            }
        }
        for (item = 0; item < manager->free_block_count; item++) {
            const MemoryFreeBlock *block = &manager->free_blocks[item];
            if ((!has_previous || block->start_kb > previous_start)
                && block->start_kb < selected_start) {
                selected.pid = 0;
                selected.start_kb = block->start_kb;
                selected.size_kb = block->size_kb;
                selected.is_allocated = 0;
                selected_start = block->start_kb;
                found = 1;
            }
        }
        if (!found) {
            return MEMORY_RESULT_CORRUPT;
        }
        *region = selected;
        previous_start = selected_start;
        has_previous = 1;
    }
    return MEMORY_RESULT_OK;
}

MemoryResult memory_manager_check_integrity(const MemoryManager *manager)
{
    uint64_t accounted_kb = 0;
    size_t index;
    size_t other;

    if (manager == NULL) {
        return MEMORY_RESULT_INVALID_ARGUMENT;
    }
    if (!manager_is_initialized(manager)) {
        return MEMORY_RESULT_NOT_INITIALIZED;
    }
    if (manager->total_memory_kb == 0
        || !strategy_is_valid(manager->strategy)
        || manager->allocation_limit == 0
        || manager->allocation_limit > SHADOW_MEMORY_MAX_ALLOCATIONS
        || manager->allocation_count > manager->allocation_limit
        || manager->free_block_count > SHADOW_MEMORY_MAX_FREE_BLOCKS) {
        return MEMORY_RESULT_CORRUPT;
    }

    for (index = 0; index < manager->allocation_count; index++) {
        const MemoryAllocation *allocation = &manager->allocations[index];
        uint64_t end_kb;

        if (allocation->pid == 0 || allocation->size_kb == 0
            || allocation->start_kb
                   > UINT64_MAX - allocation->size_kb) {
            return MEMORY_RESULT_CORRUPT;
        }
        end_kb = allocation->start_kb + allocation->size_kb;
        if (end_kb > manager->total_memory_kb
            || accounted_kb > UINT64_MAX - allocation->size_kb) {
            return MEMORY_RESULT_CORRUPT;
        }
        accounted_kb += allocation->size_kb;
        for (other = 0; other < index; other++) {
            const MemoryAllocation *prior = &manager->allocations[other];
            uint64_t prior_end = prior->start_kb + prior->size_kb;
            if (prior->pid == allocation->pid
                || (allocation->start_kb < prior_end
                    && prior->start_kb < end_kb)) {
                return MEMORY_RESULT_CORRUPT;
            }
        }
        for (other = 0; other < manager->free_block_count; other++) {
            const MemoryFreeBlock *block = &manager->free_blocks[other];
            uint64_t block_end;
            if (block->size_kb == 0
                || block->start_kb > UINT64_MAX - block->size_kb) {
                return MEMORY_RESULT_CORRUPT;
            }
            block_end = block->start_kb + block->size_kb;
            if (allocation->start_kb < block_end
                && block->start_kb < end_kb) {
                return MEMORY_RESULT_CORRUPT;
            }
        }
    }

    for (index = 0; index < manager->free_block_count; index++) {
        const MemoryFreeBlock *block = &manager->free_blocks[index];
        uint64_t end_kb;

        if (block->size_kb == 0
            || block->start_kb > UINT64_MAX - block->size_kb) {
            return MEMORY_RESULT_CORRUPT;
        }
        end_kb = block->start_kb + block->size_kb;
        if (end_kb > manager->total_memory_kb
            || accounted_kb > UINT64_MAX - block->size_kb
            || (index > 0
                && manager->free_blocks[index - 1].start_kb
                       + manager->free_blocks[index - 1].size_kb
                       >= block->start_kb)) {
            return MEMORY_RESULT_CORRUPT;
        }
        accounted_kb += block->size_kb;
    }
    return accounted_kb == manager->total_memory_kb
        ? MEMORY_RESULT_OK
        : MEMORY_RESULT_CORRUPT;
}

MemoryResult memory_manager_get_statistics(const MemoryManager *manager,
                                           MemoryStatistics *statistics)
{
    MemoryStatistics calculated = {0};
    size_t index;
    MemoryResult result;

    if (manager == NULL || statistics == NULL) {
        return MEMORY_RESULT_INVALID_ARGUMENT;
    }
    result = memory_manager_check_integrity(manager);
    if (result != MEMORY_RESULT_OK) {
        return result;
    }

    calculated.total_memory_kb = manager->total_memory_kb;
    calculated.active_allocations = manager->allocation_count;
    calculated.free_block_count = manager->free_block_count;
    for (index = 0; index < manager->allocation_count; index++) {
        calculated.allocated_memory_kb +=
            manager->allocations[index].size_kb;
    }
    for (index = 0; index < manager->free_block_count; index++) {
        uint64_t block_size = manager->free_blocks[index].size_kb;
        calculated.free_memory_kb += block_size;
        if (block_size > calculated.largest_free_block_kb) {
            calculated.largest_free_block_kb = block_size;
        }
        if (calculated.smallest_free_block_kb == 0
            || block_size < calculated.smallest_free_block_kb) {
            calculated.smallest_free_block_kb = block_size;
        }
    }
    if (calculated.free_memory_kb > 0) {
        calculated.external_fragmentation_percent =
            (1.0 - (double)calculated.largest_free_block_kb
                       / (double)calculated.free_memory_kb)
            * 100.0;
    }
    *statistics = calculated;
    return MEMORY_RESULT_OK;
}

MemoryResult memory_manager_allocate(MemoryManager *manager,
                                     const ProcessManager *process_manager,
                                     ProcessId pid,
                                     uint64_t size_kb,
                                     uint64_t *start_kb)
{
    const ProcessControlBlock *process;
    MemoryResult integrity;
    size_t selected = SIZE_MAX;
    size_t index;

    if (manager == NULL || process_manager == NULL || start_kb == NULL) {
        return MEMORY_RESULT_INVALID_ARGUMENT;
    }
    if (!manager_is_initialized(manager)) {
        return MEMORY_RESULT_NOT_INITIALIZED;
    }
    integrity = memory_manager_check_integrity(manager);
    if (integrity != MEMORY_RESULT_OK) {
        return integrity;
    }
    if (pid == 0) {
        return MEMORY_RESULT_INVALID_PID;
    }
    process = process_manager_find(process_manager, pid);
    if (process == NULL) {
        return MEMORY_RESULT_PROCESS_NOT_FOUND;
    }
    if (process->state == PROCESS_STATE_TERMINATED) {
        return MEMORY_RESULT_PROCESS_TERMINATED;
    }
    if (size_kb == 0 || size_kb > manager->total_memory_kb) {
        return MEMORY_RESULT_INVALID_SIZE;
    }
    if (find_allocation_index(manager, pid) != manager->allocation_count) {
        return MEMORY_RESULT_DUPLICATE_ALLOCATION;
    }
    if (manager->allocation_count == manager->allocation_limit) {
        return MEMORY_RESULT_ALLOCATION_TABLE_FULL;
    }

    for (index = 0; index < manager->free_block_count; index++) {
        const MemoryFreeBlock *block = &manager->free_blocks[index];
        const MemoryFreeBlock *best;
        if (block->size_kb < size_kb) {
            continue;
        }
        if (selected == SIZE_MAX) {
            selected = index;
            continue;
        }
        best = &manager->free_blocks[selected];
        if ((manager->strategy == MEMORY_STRATEGY_BEST_FIT
             && block->size_kb < best->size_kb)
            || (manager->strategy == MEMORY_STRATEGY_WORST_FIT
                && block->size_kb > best->size_kb)) {
            selected = index;
        }
    }
    if (selected == SIZE_MAX) {
        return MEMORY_RESULT_INSUFFICIENT_MEMORY;
    }
    if (manager->free_blocks[selected].start_kb
        > UINT64_MAX - size_kb) {
        return MEMORY_RESULT_OVERFLOW;
    }

    manager->allocations[manager->allocation_count].pid = pid;
    manager->allocations[manager->allocation_count].start_kb =
        manager->free_blocks[selected].start_kb;
    manager->allocations[manager->allocation_count].size_kb = size_kb;
    *start_kb = manager->free_blocks[selected].start_kb;
    manager->allocation_count++;

    if (manager->free_blocks[selected].size_kb == size_kb) {
        memmove(&manager->free_blocks[selected],
                &manager->free_blocks[selected + 1],
                (manager->free_block_count - selected - 1)
                    * sizeof(manager->free_blocks[0]));
        manager->free_block_count--;
    } else {
        manager->free_blocks[selected].start_kb += size_kb;
        manager->free_blocks[selected].size_kb -= size_kb;
    }
    return MEMORY_RESULT_OK;
}

MemoryResult memory_manager_free(MemoryManager *manager, ProcessId pid)
{
    size_t allocation_index;
    size_t insertion_index = 0;
    size_t next_index;
    uint64_t start_kb;
    uint64_t size_kb;
    uint64_t end_kb;
    uint64_t previous_end = 0;
    int merge_previous;
    int merge_next;
    MemoryResult integrity;

    if (manager == NULL) {
        return MEMORY_RESULT_INVALID_ARGUMENT;
    }
    if (!manager_is_initialized(manager)) {
        return MEMORY_RESULT_NOT_INITIALIZED;
    }
    integrity = memory_manager_check_integrity(manager);
    if (integrity != MEMORY_RESULT_OK) {
        return integrity;
    }
    if (pid == 0) {
        return MEMORY_RESULT_INVALID_PID;
    }
    allocation_index = find_allocation_index(manager, pid);
    if (allocation_index == manager->allocation_count) {
        return MEMORY_RESULT_ALLOCATION_NOT_FOUND;
    }

    start_kb = manager->allocations[allocation_index].start_kb;
    size_kb = manager->allocations[allocation_index].size_kb;
    if (start_kb > UINT64_MAX - size_kb) {
        return MEMORY_RESULT_OVERFLOW;
    }
    end_kb = start_kb + size_kb;
    while (insertion_index < manager->free_block_count
           && manager->free_blocks[insertion_index].start_kb < start_kb) {
        insertion_index++;
    }
    if (insertion_index > 0) {
        const MemoryFreeBlock *previous =
            &manager->free_blocks[insertion_index - 1];
        if (previous->start_kb
            > UINT64_MAX - previous->size_kb) {
            return MEMORY_RESULT_CORRUPT;
        }
        previous_end = previous->start_kb + previous->size_kb;
        if (previous_end > start_kb) {
            return MEMORY_RESULT_CORRUPT;
        }
    }
    next_index = insertion_index;
    if (next_index < manager->free_block_count
        && manager->free_blocks[next_index].start_kb < end_kb) {
        return MEMORY_RESULT_CORRUPT;
    }
    merge_previous = insertion_index > 0 && previous_end == start_kb;
    merge_next = next_index < manager->free_block_count
        && manager->free_blocks[next_index].start_kb == end_kb;
    if (!merge_previous && !merge_next
        && manager->free_block_count == SHADOW_MEMORY_MAX_FREE_BLOCKS) {
        return MEMORY_RESULT_FREE_BLOCK_TABLE_FULL;
    }

    if (merge_previous) {
        manager->free_blocks[insertion_index - 1].size_kb += size_kb;
        if (merge_next) {
            manager->free_blocks[insertion_index - 1].size_kb +=
                manager->free_blocks[next_index].size_kb;
            memmove(&manager->free_blocks[next_index],
                    &manager->free_blocks[next_index + 1],
                    (manager->free_block_count - next_index - 1)
                        * sizeof(manager->free_blocks[0]));
            manager->free_block_count--;
        }
    } else if (merge_next) {
        manager->free_blocks[next_index].start_kb = start_kb;
        manager->free_blocks[next_index].size_kb += size_kb;
    } else {
        memmove(&manager->free_blocks[insertion_index + 1],
                &manager->free_blocks[insertion_index],
                (manager->free_block_count - insertion_index)
                    * sizeof(manager->free_blocks[0]));
        manager->free_blocks[insertion_index].start_kb = start_kb;
        manager->free_blocks[insertion_index].size_kb = size_kb;
        manager->free_block_count++;
    }

    memmove(&manager->allocations[allocation_index],
            &manager->allocations[allocation_index + 1],
            (manager->allocation_count - allocation_index - 1)
                * sizeof(manager->allocations[0]));
    manager->allocation_count--;
    return MEMORY_RESULT_OK;
}
