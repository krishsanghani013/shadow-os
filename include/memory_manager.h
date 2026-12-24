#ifndef SHADOW_MEMORY_MANAGER_H
#define SHADOW_MEMORY_MANAGER_H

#include <stddef.h>
#include <stdint.h>

#include "process_manager.h"

#define SHADOW_MEMORY_DEFAULT_CAPACITY_KB UINT64_C(1048576)
#define SHADOW_MEMORY_MAX_ALLOCATIONS SHADOW_PROCESS_CAPACITY
#define SHADOW_MEMORY_MAX_FREE_BLOCKS (SHADOW_PROCESS_CAPACITY + 1)
#define SHADOW_MEMORY_MAX_REGIONS \
    (SHADOW_MEMORY_MAX_ALLOCATIONS + SHADOW_MEMORY_MAX_FREE_BLOCKS)

typedef enum {
    MEMORY_STRATEGY_FIRST_FIT = 0,
    MEMORY_STRATEGY_BEST_FIT,
    MEMORY_STRATEGY_WORST_FIT
} MemoryAllocationStrategy;

typedef enum {
    MEMORY_RESULT_OK = 0,
    MEMORY_RESULT_INVALID_ARGUMENT,
    MEMORY_RESULT_NOT_INITIALIZED,
    MEMORY_RESULT_ALREADY_INITIALIZED,
    MEMORY_RESULT_INVALID_PID,
    MEMORY_RESULT_PROCESS_NOT_FOUND,
    MEMORY_RESULT_PROCESS_TERMINATED,
    MEMORY_RESULT_INVALID_SIZE,
    MEMORY_RESULT_DUPLICATE_ALLOCATION,
    MEMORY_RESULT_ALLOCATION_TABLE_FULL,
    MEMORY_RESULT_INSUFFICIENT_MEMORY,
    MEMORY_RESULT_ALLOCATION_NOT_FOUND,
    MEMORY_RESULT_INVALID_STRATEGY,
    MEMORY_RESULT_FREE_BLOCK_TABLE_FULL,
    MEMORY_RESULT_OVERFLOW,
    MEMORY_RESULT_CORRUPT
} MemoryResult;

typedef struct {
    ProcessId pid;
    uint64_t start_kb;
    uint64_t size_kb;
} MemoryAllocation;

typedef struct {
    uint64_t start_kb;
    uint64_t size_kb;
} MemoryFreeBlock;

typedef struct {
    uint64_t start_kb;
    uint64_t size_kb;
    ProcessId pid;
    int is_allocated;
} MemoryRegion;

typedef struct {
    uint64_t total_memory_kb;
    uint64_t allocated_memory_kb;
    uint64_t free_memory_kb;
    size_t active_allocations;
    size_t free_block_count;
    uint64_t largest_free_block_kb;
    uint64_t smallest_free_block_kb;
    double external_fragmentation_percent;
} MemoryStatistics;

typedef struct MemoryManager {
    uint32_t initialized;
    uint64_t total_memory_kb;
    MemoryAllocationStrategy strategy;
    size_t allocation_limit;
    size_t allocation_count;
    MemoryAllocation allocations[SHADOW_MEMORY_MAX_ALLOCATIONS];
    size_t free_block_count;
    MemoryFreeBlock free_blocks[SHADOW_MEMORY_MAX_FREE_BLOCKS];
} MemoryManager;

/* Zero-initialize a manager before calling either initializer. */
MemoryResult memory_manager_initialize(MemoryManager *manager);
MemoryResult memory_manager_initialize_with_capacity(MemoryManager *manager,
                                                     uint64_t capacity_kb);
MemoryResult memory_manager_initialize_with_limits(MemoryManager *manager,
                                                   uint64_t capacity_kb,
                                                   size_t allocation_limit);
void memory_manager_shutdown(MemoryManager *manager);
MemoryResult memory_manager_allocate(MemoryManager *manager,
                                     const ProcessManager *process_manager,
                                     ProcessId pid,
                                     uint64_t size_kb,
                                     uint64_t *start_kb);
MemoryResult memory_manager_free(MemoryManager *manager, ProcessId pid);
MemoryResult memory_manager_set_strategy(MemoryManager *manager,
                                         MemoryAllocationStrategy strategy);
MemoryResult memory_manager_get_strategy(
    const MemoryManager *manager,
    MemoryAllocationStrategy *strategy);
const char *memory_strategy_name(MemoryAllocationStrategy strategy);
const char *memory_result_name(MemoryResult result);
const MemoryAllocation *memory_manager_find_allocation(
    const MemoryManager *manager, ProcessId pid);
const MemoryAllocation *memory_manager_allocation_at(
    const MemoryManager *manager, size_t index);
const MemoryFreeBlock *memory_manager_free_block_at(
    const MemoryManager *manager, size_t index);
size_t memory_manager_region_count(const MemoryManager *manager);
MemoryResult memory_manager_region_at(const MemoryManager *manager,
                                      size_t index,
                                      MemoryRegion *region);
MemoryResult memory_manager_get_statistics(const MemoryManager *manager,
                                           MemoryStatistics *statistics);
MemoryResult memory_manager_check_integrity(const MemoryManager *manager);

#endif
