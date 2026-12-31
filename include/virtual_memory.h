#ifndef SHADOW_VIRTUAL_MEMORY_H
#define SHADOW_VIRTUAL_MEMORY_H

#include <stddef.h>
#include <stdint.h>

#include "process_manager.h"

#define SHADOW_VM_PAGE_SIZE_BYTES UINT32_C(4096)
#define SHADOW_VM_PAGES_PER_PROCESS 256
#define SHADOW_VM_ADDRESS_SPACE_BYTES \
    (SHADOW_VM_PAGE_SIZE_BYTES * SHADOW_VM_PAGES_PER_PROCESS)
#define SHADOW_VM_DEFAULT_FRAME_COUNT 64
#define SHADOW_VM_MAX_FRAME_COUNT 64
#define SHADOW_VM_MAX_TRACE_REFERENCES 256

typedef enum {
    VM_REPLACEMENT_FIFO = 0,
    VM_REPLACEMENT_LRU,
    VM_REPLACEMENT_OPTIMAL
} VMReplacementPolicy;

typedef enum {
    VM_ACCESS_READ = 0,
    VM_ACCESS_WRITE
} VMAccessMode;

typedef enum {
    VM_RESULT_OK = 0,
    VM_RESULT_INVALID_ARGUMENT,
    VM_RESULT_NOT_INITIALIZED,
    VM_RESULT_ALREADY_INITIALIZED,
    VM_RESULT_INVALID_PID,
    VM_RESULT_PROCESS_NOT_FOUND,
    VM_RESULT_PROCESS_TERMINATED,
    VM_RESULT_ADDRESS_SPACE_TABLE_FULL,
    VM_RESULT_ADDRESS_SPACE_NOT_FOUND,
    VM_RESULT_ADDRESS_SPACE_EXISTS,
    VM_RESULT_ADDRESS_OUT_OF_RANGE,
    VM_RESULT_PAGE_NOT_RESIDENT,
    VM_RESULT_LOOKAHEAD_REQUIRED,
    VM_RESULT_INVALID_POLICY,
    VM_RESULT_INVALID_ACCESS_MODE,
    VM_RESULT_INVALID_TRACE,
    VM_RESULT_SEQUENCE_OVERFLOW,
    VM_RESULT_CORRUPT
} VMResult;

typedef struct {
    uint8_t backed;
    uint8_t present;
    uint16_t frame_index;
} VMPageTableEntry;

typedef struct {
    uint32_t occupied;
    uint32_t committed;
    ProcessId pid;
    VMPageTableEntry pages[SHADOW_VM_PAGES_PER_PROCESS];
} VMAddressSpace;

typedef struct {
    uint32_t occupied;
    ProcessId pid;
    uint16_t page_number;
    uint64_t load_sequence;
    uint64_t last_access_sequence;
} VMPhysicalFrame;

typedef struct {
    ProcessId pid;
    size_t backed_pages;
    size_t resident_pages;
} VMAddressSpaceInfo;

typedef struct {
    ProcessId pid;
    uint16_t page_number;
    int occupied;
} VMFrameInfo;

typedef struct {
    size_t frame_count;
    size_t free_frames;
    size_t resident_pages;
    size_t address_spaces;
    uint64_t accesses;
    uint64_t hits;
    uint64_t page_faults;
    uint64_t evictions;
    double hit_rate_percent;
} VMStatistics;

typedef struct {
    size_t reference_count;
    size_t frame_count;
    uint64_t hits;
    uint64_t page_faults;
    uint64_t evictions;
    int32_t final_frame_pages[SHADOW_VM_MAX_FRAME_COUNT];
} VMTraceResult;

typedef struct VirtualMemoryManager {
    uint32_t initialized;
    ProcessManager *process_manager;
    VMReplacementPolicy replacement_policy;
    size_t frame_count;
    uint64_t access_sequence;
    uint64_t accesses;
    uint64_t hits;
    uint64_t page_faults;
    uint64_t evictions;
    VMAddressSpace address_spaces[SHADOW_PROCESS_CAPACITY];
    VMPhysicalFrame frames[SHADOW_VM_MAX_FRAME_COUNT];
} VirtualMemoryManager;

/* Zero-initialize a manager before initialization. */
VMResult virtual_memory_manager_initialize(VirtualMemoryManager *manager,
                                           ProcessManager *process_manager);
VMResult virtual_memory_manager_initialize_with_frames(
    VirtualMemoryManager *manager,
    ProcessManager *process_manager,
    size_t frame_count);
void virtual_memory_manager_shutdown(VirtualMemoryManager *manager);

/* These two functions are intended for ProcessLifecycle hook callbacks. */
VMResult virtual_memory_prepare_process(VirtualMemoryManager *manager,
                                        ProcessId pid);
VMResult virtual_memory_commit_process_creation(VirtualMemoryManager *manager,
                                                ProcessId pid);
void virtual_memory_rollback_process_creation(VirtualMemoryManager *manager,
                                              ProcessId pid);
VMResult virtual_memory_can_release_process(
    const VirtualMemoryManager *manager, ProcessId pid);
VMResult virtual_memory_release_process(VirtualMemoryManager *manager,
                                        ProcessId pid);

VMResult virtual_memory_get_address_space_info(
    const VirtualMemoryManager *manager,
    ProcessId pid,
    VMAddressSpaceInfo *info);
VMResult virtual_memory_get_page_table_entry(
    const VirtualMemoryManager *manager,
    ProcessId pid,
    uint16_t page_number,
    VMPageTableEntry *entry);
VMResult virtual_memory_get_frame_info(const VirtualMemoryManager *manager,
                                       size_t frame_index,
                                       VMFrameInfo *info);
VMResult virtual_memory_translate(const VirtualMemoryManager *manager,
                                  ProcessId pid,
                                  uint32_t virtual_address,
                                  uint32_t *physical_address);
VMResult virtual_memory_access(VirtualMemoryManager *manager,
                               ProcessId pid,
                               uint32_t virtual_address,
                               VMAccessMode mode,
                               uint32_t *physical_address);
VMResult virtual_memory_set_replacement_policy(
    VirtualMemoryManager *manager, VMReplacementPolicy policy);
VMResult virtual_memory_get_replacement_policy(
    const VirtualMemoryManager *manager,
    VMReplacementPolicy *policy);
VMResult virtual_memory_simulate_trace(
    const VirtualMemoryManager *manager,
    ProcessId pid,
    const uint16_t *page_references,
    size_t reference_count,
    VMReplacementPolicy policy,
    VMTraceResult *result);
VMResult virtual_memory_get_statistics(const VirtualMemoryManager *manager,
                                       VMStatistics *statistics);
VMResult virtual_memory_check_integrity(
    const VirtualMemoryManager *manager);
const char *virtual_memory_result_name(VMResult result);
const char *virtual_memory_policy_name(VMReplacementPolicy policy);

#endif
