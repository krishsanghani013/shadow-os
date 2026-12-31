#include <limits.h>
#include <string.h>

#include "virtual_memory.h"

#define VM_MANAGER_INITIALIZED UINT32_C(0x564D4D31)

typedef struct {
    int32_t page_number;
    uint64_t load_sequence;
    uint64_t last_access_sequence;
} VMTraceFrame;

static int manager_is_initialized(const VirtualMemoryManager *manager)
{
    return manager != NULL
        && manager->initialized == VM_MANAGER_INITIALIZED
        && manager->process_manager != NULL;
}

static int policy_is_valid(VMReplacementPolicy policy)
{
    return policy >= VM_REPLACEMENT_FIFO
        && policy <= VM_REPLACEMENT_OPTIMAL;
}

static VMAddressSpace *find_space_mutable(VirtualMemoryManager *manager,
                                          ProcessId pid)
{
    size_t index;

    for (index = 0; index < SHADOW_PROCESS_CAPACITY; index++) {
        if (manager->address_spaces[index].occupied
            && manager->address_spaces[index].pid == pid) {
            return &manager->address_spaces[index];
        }
    }
    return NULL;
}

static const VMAddressSpace *find_space(const VirtualMemoryManager *manager,
                                        ProcessId pid)
{
    size_t index;

    for (index = 0; index < SHADOW_PROCESS_CAPACITY; index++) {
        if (manager->address_spaces[index].occupied
            && manager->address_spaces[index].pid == pid) {
            return &manager->address_spaces[index];
        }
    }
    return NULL;
}

static VMResult validate_active_process(const VirtualMemoryManager *manager,
                                       ProcessId pid)
{
    const ProcessControlBlock *process;

    if (pid == 0) {
        return VM_RESULT_INVALID_PID;
    }
    process = process_manager_find(manager->process_manager, pid);
    if (process == NULL) {
        return VM_RESULT_PROCESS_NOT_FOUND;
    }
    if (process->state == PROCESS_STATE_TERMINATED) {
        return VM_RESULT_PROCESS_TERMINATED;
    }
    return VM_RESULT_OK;
}

VMResult virtual_memory_manager_initialize_with_frames(
    VirtualMemoryManager *manager,
    ProcessManager *process_manager,
    size_t frame_count)
{
    if (manager == NULL || process_manager == NULL) {
        return VM_RESULT_INVALID_ARGUMENT;
    }
    if (manager->initialized == VM_MANAGER_INITIALIZED) {
        return VM_RESULT_ALREADY_INITIALIZED;
    }
    if (process_manager->initialized != 1 || frame_count == 0
        || frame_count > SHADOW_VM_MAX_FRAME_COUNT) {
        return VM_RESULT_INVALID_ARGUMENT;
    }
    memset(manager, 0, sizeof(*manager));
    manager->initialized = VM_MANAGER_INITIALIZED;
    manager->process_manager = process_manager;
    manager->replacement_policy = VM_REPLACEMENT_FIFO;
    manager->frame_count = frame_count;
    return VM_RESULT_OK;
}

VMResult virtual_memory_manager_initialize(VirtualMemoryManager *manager,
                                           ProcessManager *process_manager)
{
    return virtual_memory_manager_initialize_with_frames(
        manager, process_manager, SHADOW_VM_DEFAULT_FRAME_COUNT);
}

void virtual_memory_manager_shutdown(VirtualMemoryManager *manager)
{
    if (manager != NULL) {
        memset(manager, 0, sizeof(*manager));
    }
}

VMResult virtual_memory_prepare_process(VirtualMemoryManager *manager,
                                        ProcessId pid)
{
    size_t index;
    VMResult integrity;

    if (manager == NULL) {
        return VM_RESULT_INVALID_ARGUMENT;
    }
    if (!manager_is_initialized(manager)) {
        return VM_RESULT_NOT_INITIALIZED;
    }
    integrity = virtual_memory_check_integrity(manager);
    if (integrity != VM_RESULT_OK) {
        return integrity;
    }
    if (pid == 0) {
        return VM_RESULT_INVALID_PID;
    }
    if (pid != manager->process_manager->next_pid
        || process_manager_find(manager->process_manager, pid) != NULL) {
        return VM_RESULT_INVALID_PID;
    }
    if (find_space(manager, pid) != NULL) {
        return VM_RESULT_ADDRESS_SPACE_EXISTS;
    }
    for (index = 0; index < SHADOW_PROCESS_CAPACITY; index++) {
        if (!manager->address_spaces[index].occupied) {
            VMAddressSpace *space = &manager->address_spaces[index];
            memset(space, 0, sizeof(*space));
            space->occupied = 1;
            space->pid = pid;
            return VM_RESULT_OK;
        }
    }
    return VM_RESULT_ADDRESS_SPACE_TABLE_FULL;
}

VMResult virtual_memory_commit_process_creation(VirtualMemoryManager *manager,
                                                ProcessId pid)
{
    VMAddressSpace *space;

    if (manager == NULL) {
        return VM_RESULT_INVALID_ARGUMENT;
    }
    if (!manager_is_initialized(manager)) {
        return VM_RESULT_NOT_INITIALIZED;
    }
    space = find_space_mutable(manager, pid);
    if (space == NULL || space->committed
        || process_manager_find(manager->process_manager, pid) == NULL) {
        return VM_RESULT_CORRUPT;
    }
    space->committed = 1;
    return VM_RESULT_OK;
}

void virtual_memory_rollback_process_creation(VirtualMemoryManager *manager,
                                              ProcessId pid)
{
    VMAddressSpace *space;

    if (!manager_is_initialized(manager) || pid == 0) {
        return;
    }
    space = find_space_mutable(manager, pid);
    if (space != NULL && !space->committed) {
        memset(space, 0, sizeof(*space));
    }
}

VMResult virtual_memory_check_integrity(
    const VirtualMemoryManager *manager)
{
    size_t space_index;
    size_t frame_index;
    size_t other;

    if (manager == NULL) {
        return VM_RESULT_INVALID_ARGUMENT;
    }
    if (!manager_is_initialized(manager)) {
        return VM_RESULT_NOT_INITIALIZED;
    }
    if (manager->frame_count == 0
        || manager->frame_count > SHADOW_VM_MAX_FRAME_COUNT
        || !policy_is_valid(manager->replacement_policy)
        || manager->access_sequence != manager->accesses
        || manager->hits > manager->accesses
        || manager->page_faults != manager->accesses - manager->hits
        || manager->evictions > manager->page_faults) {
        return VM_RESULT_CORRUPT;
    }

    for (space_index = 0; space_index < SHADOW_PROCESS_CAPACITY;
         space_index++) {
        const VMAddressSpace *space = &manager->address_spaces[space_index];
        if (!space->occupied) {
            size_t page;
            if (space->pid != 0 || space->committed != 0) {
                return VM_RESULT_CORRUPT;
            }
            for (page = 0; page < SHADOW_VM_PAGES_PER_PROCESS; page++) {
                if (space->pages[page].backed != 0
                    || space->pages[page].present != 0
                    || space->pages[page].frame_index != 0) {
                    return VM_RESULT_CORRUPT;
                }
            }
            continue;
        }
        if (space->occupied != 1 || space->committed > 1 || space->pid == 0) {
            return VM_RESULT_CORRUPT;
        }
        if (space->committed) {
            const ProcessControlBlock *process =
                process_manager_find(manager->process_manager, space->pid);
            if (process == NULL || process->state == PROCESS_STATE_TERMINATED) {
                return VM_RESULT_CORRUPT;
            }
        } else if (space->pid != manager->process_manager->next_pid
                   || process_manager_find(manager->process_manager,
                                           space->pid)
                          != NULL) {
            return VM_RESULT_CORRUPT;
        }
        for (other = 0; other < space_index; other++) {
            if (manager->address_spaces[other].occupied
                && manager->address_spaces[other].pid == space->pid) {
                return VM_RESULT_CORRUPT;
            }
        }
        for (frame_index = 0; frame_index < SHADOW_VM_PAGES_PER_PROCESS;
             frame_index++) {
            const VMPageTableEntry *entry = &space->pages[frame_index];
            if (entry->backed > 1 || entry->present > 1) {
                return VM_RESULT_CORRUPT;
            }
            if (entry->present
                && (!entry->backed || entry->frame_index >= manager->frame_count
                    || !manager->frames[entry->frame_index].occupied
                    || manager->frames[entry->frame_index].pid != space->pid
                    || manager->frames[entry->frame_index].page_number
                           != frame_index)) {
                return VM_RESULT_CORRUPT;
            }
            if (!entry->present && entry->frame_index != 0) {
                return VM_RESULT_CORRUPT;
            }
        }
    }

    for (frame_index = 0; frame_index < manager->frame_count; frame_index++) {
        const VMPhysicalFrame *frame = &manager->frames[frame_index];
        const VMAddressSpace *space;
        const VMPageTableEntry *entry;
        if (frame->occupied > 1) {
            return VM_RESULT_CORRUPT;
        }
        if (!frame->occupied) {
            if (frame->pid != 0 || frame->load_sequence != 0
                || frame->last_access_sequence != 0) {
                return VM_RESULT_CORRUPT;
            }
            continue;
        }
        if (frame->pid == 0
            || frame->page_number >= SHADOW_VM_PAGES_PER_PROCESS
            || frame->load_sequence == 0
            || frame->last_access_sequence < frame->load_sequence) {
            return VM_RESULT_CORRUPT;
        }
        space = find_space(manager, frame->pid);
        if (space == NULL) {
            return VM_RESULT_CORRUPT;
        }
        entry = &space->pages[frame->page_number];
        if (!entry->backed || !entry->present
            || entry->frame_index != frame_index) {
            return VM_RESULT_CORRUPT;
        }
    }
    for (; frame_index < SHADOW_VM_MAX_FRAME_COUNT; frame_index++) {
        const VMPhysicalFrame *frame = &manager->frames[frame_index];
        if (frame->occupied != 0 || frame->pid != 0
            || frame->page_number != 0 || frame->load_sequence != 0
            || frame->last_access_sequence != 0) {
            return VM_RESULT_CORRUPT;
        }
    }
    return VM_RESULT_OK;
}

VMResult virtual_memory_can_release_process(
    const VirtualMemoryManager *manager, ProcessId pid)
{
    VMResult result = virtual_memory_check_integrity(manager);

    if (result != VM_RESULT_OK) {
        return result;
    }
    if (pid == 0) {
        return VM_RESULT_INVALID_PID;
    }
    if (process_manager_find(manager->process_manager, pid) == NULL) {
        return VM_RESULT_PROCESS_NOT_FOUND;
    }
    return find_space(manager, pid) == NULL
        ? VM_RESULT_ADDRESS_SPACE_NOT_FOUND
        : VM_RESULT_OK;
}

VMResult virtual_memory_release_process(VirtualMemoryManager *manager,
                                        ProcessId pid)
{
    VMAddressSpace *space;
    size_t frame_index;
    VMResult result = virtual_memory_can_release_process(manager, pid);

    if (result != VM_RESULT_OK) {
        return result;
    }
    space = find_space_mutable(manager, pid);
    for (frame_index = 0; frame_index < manager->frame_count; frame_index++) {
        if (manager->frames[frame_index].occupied
            && manager->frames[frame_index].pid == pid) {
            memset(&manager->frames[frame_index], 0,
                   sizeof(manager->frames[frame_index]));
        }
    }
    memset(space, 0, sizeof(*space));
    return VM_RESULT_OK;
}

VMResult virtual_memory_get_address_space_info(
    const VirtualMemoryManager *manager,
    ProcessId pid,
    VMAddressSpaceInfo *info)
{
    const VMAddressSpace *space;
    size_t page;
    VMResult result;

    if (manager == NULL || info == NULL) {
        return VM_RESULT_INVALID_ARGUMENT;
    }
    result = virtual_memory_check_integrity(manager);
    if (result != VM_RESULT_OK) {
        return result;
    }
    result = validate_active_process(manager, pid);
    if (result != VM_RESULT_OK) {
        return result;
    }
    space = find_space(manager, pid);
    if (space == NULL) {
        return VM_RESULT_ADDRESS_SPACE_NOT_FOUND;
    }
    info->pid = pid;
    info->backed_pages = 0;
    info->resident_pages = 0;
    for (page = 0; page < SHADOW_VM_PAGES_PER_PROCESS; page++) {
        info->backed_pages += space->pages[page].backed != 0;
        info->resident_pages += space->pages[page].present != 0;
    }
    return VM_RESULT_OK;
}

VMResult virtual_memory_get_page_table_entry(
    const VirtualMemoryManager *manager,
    ProcessId pid,
    uint16_t page_number,
    VMPageTableEntry *entry)
{
    const VMAddressSpace *space;
    VMResult result;

    if (manager == NULL || entry == NULL) {
        return VM_RESULT_INVALID_ARGUMENT;
    }
    if (page_number >= SHADOW_VM_PAGES_PER_PROCESS) {
        return VM_RESULT_ADDRESS_OUT_OF_RANGE;
    }
    result = virtual_memory_check_integrity(manager);
    if (result != VM_RESULT_OK) {
        return result;
    }
    result = validate_active_process(manager, pid);
    if (result != VM_RESULT_OK) {
        return result;
    }
    space = find_space(manager, pid);
    if (space == NULL) {
        return VM_RESULT_ADDRESS_SPACE_NOT_FOUND;
    }
    *entry = space->pages[page_number];
    return VM_RESULT_OK;
}

VMResult virtual_memory_get_frame_info(const VirtualMemoryManager *manager,
                                       size_t frame_index,
                                       VMFrameInfo *info)
{
    const VMPhysicalFrame *frame;
    VMResult result;

    if (manager == NULL || info == NULL) {
        return VM_RESULT_INVALID_ARGUMENT;
    }
    result = virtual_memory_check_integrity(manager);
    if (result != VM_RESULT_OK) {
        return result;
    }
    if (frame_index >= manager->frame_count) {
        return VM_RESULT_INVALID_ARGUMENT;
    }
    frame = &manager->frames[frame_index];
    info->occupied = frame->occupied != 0;
    info->pid = frame->occupied ? frame->pid : 0;
    info->page_number = frame->occupied ? frame->page_number : 0;
    return VM_RESULT_OK;
}

VMResult virtual_memory_translate(const VirtualMemoryManager *manager,
                                  ProcessId pid,
                                  uint32_t virtual_address,
                                  uint32_t *physical_address)
{
    const VMAddressSpace *space;
    uint32_t page_number;
    uint32_t offset;
    const VMPageTableEntry *entry;
    VMResult result;

    if (manager == NULL || physical_address == NULL) {
        return VM_RESULT_INVALID_ARGUMENT;
    }
    if (virtual_address >= SHADOW_VM_ADDRESS_SPACE_BYTES) {
        return VM_RESULT_ADDRESS_OUT_OF_RANGE;
    }
    result = virtual_memory_check_integrity(manager);
    if (result != VM_RESULT_OK) {
        return result;
    }
    result = validate_active_process(manager, pid);
    if (result != VM_RESULT_OK) {
        return result;
    }
    space = find_space(manager, pid);
    if (space == NULL) {
        return VM_RESULT_ADDRESS_SPACE_NOT_FOUND;
    }
    page_number = virtual_address / SHADOW_VM_PAGE_SIZE_BYTES;
    offset = virtual_address % SHADOW_VM_PAGE_SIZE_BYTES;
    entry = &space->pages[page_number];
    if (!entry->present) {
        return VM_RESULT_PAGE_NOT_RESIDENT;
    }
    *physical_address =
        (uint32_t)entry->frame_index * SHADOW_VM_PAGE_SIZE_BYTES + offset;
    return VM_RESULT_OK;
}

static size_t select_live_victim(const VirtualMemoryManager *manager)
{
    size_t frame_index;
    size_t victim = SIZE_MAX;
    uint64_t oldest = UINT64_MAX;

    for (frame_index = 0; frame_index < manager->frame_count; frame_index++) {
        const VMPhysicalFrame *frame = &manager->frames[frame_index];
        uint64_t order;
        if (!frame->occupied) {
            continue;
        }
        order = manager->replacement_policy == VM_REPLACEMENT_FIFO
            ? frame->load_sequence
            : frame->last_access_sequence;
        if (order < oldest) {
            oldest = order;
            victim = frame_index;
        }
    }
    return victim;
}

VMResult virtual_memory_access(VirtualMemoryManager *manager,
                               ProcessId pid,
                               uint32_t virtual_address,
                               VMAccessMode mode,
                               uint32_t *physical_address)
{
    VMAddressSpace *space;
    uint32_t page_number;
    uint32_t offset;
    VMPageTableEntry *entry;
    VMAddressSpace *victim_space = NULL;
    size_t frame_index;
    int is_fault;
    VMResult result;

    if (manager == NULL || physical_address == NULL) {
        return VM_RESULT_INVALID_ARGUMENT;
    }
    if (mode != VM_ACCESS_READ && mode != VM_ACCESS_WRITE) {
        return VM_RESULT_INVALID_ACCESS_MODE;
    }
    if (virtual_address >= SHADOW_VM_ADDRESS_SPACE_BYTES) {
        return VM_RESULT_ADDRESS_OUT_OF_RANGE;
    }
    result = virtual_memory_check_integrity(manager);
    if (result != VM_RESULT_OK) {
        return result;
    }
    result = validate_active_process(manager, pid);
    if (result != VM_RESULT_OK) {
        return result;
    }
    if (manager->replacement_policy == VM_REPLACEMENT_OPTIMAL) {
        return VM_RESULT_LOOKAHEAD_REQUIRED;
    }
    if (manager->access_sequence == UINT64_MAX
        || manager->accesses == UINT64_MAX) {
        return VM_RESULT_SEQUENCE_OVERFLOW;
    }
    space = find_space_mutable(manager, pid);
    if (space == NULL) {
        return VM_RESULT_ADDRESS_SPACE_NOT_FOUND;
    }
    page_number = virtual_address / SHADOW_VM_PAGE_SIZE_BYTES;
    offset = virtual_address % SHADOW_VM_PAGE_SIZE_BYTES;
    entry = &space->pages[page_number];
    is_fault = !entry->present;
    if (!is_fault && manager->hits == UINT64_MAX) {
        return VM_RESULT_SEQUENCE_OVERFLOW;
    }
    if (is_fault && manager->page_faults == UINT64_MAX) {
        return VM_RESULT_SEQUENCE_OVERFLOW;
    }

    if (is_fault) {
        for (frame_index = 0; frame_index < manager->frame_count;
             frame_index++) {
            if (!manager->frames[frame_index].occupied) {
                break;
            }
        }
        if (frame_index == manager->frame_count) {
            if (manager->evictions == UINT64_MAX) {
                return VM_RESULT_SEQUENCE_OVERFLOW;
            }
            frame_index = select_live_victim(manager);
            if (frame_index == SIZE_MAX) {
                return VM_RESULT_CORRUPT;
            }
            victim_space =
                find_space_mutable(manager, manager->frames[frame_index].pid);
            if (victim_space == NULL) {
                return VM_RESULT_CORRUPT;
            }
        }
    } else {
        frame_index = entry->frame_index;
    }

    manager->access_sequence++;
    manager->accesses++;
    if (is_fault) {
        VMPhysicalFrame *frame = &manager->frames[frame_index];
        if (frame->occupied) {
            victim_space->pages[frame->page_number].present = 0;
            victim_space->pages[frame->page_number].frame_index = 0;
            manager->evictions++;
        }
        manager->page_faults++;
        entry->backed = 1;
        entry->present = 1;
        entry->frame_index = (uint16_t)frame_index;
        frame->occupied = 1;
        frame->pid = pid;
        frame->page_number = (uint16_t)page_number;
        frame->load_sequence = manager->access_sequence;
        frame->last_access_sequence = manager->access_sequence;
    } else {
        manager->hits++;
        manager->frames[frame_index].last_access_sequence =
            manager->access_sequence;
    }
    *physical_address =
        (uint32_t)frame_index * SHADOW_VM_PAGE_SIZE_BYTES + offset;
    return VM_RESULT_OK;
}

VMResult virtual_memory_set_replacement_policy(
    VirtualMemoryManager *manager, VMReplacementPolicy policy)
{
    if (manager == NULL) {
        return VM_RESULT_INVALID_ARGUMENT;
    }
    if (!manager_is_initialized(manager)) {
        return VM_RESULT_NOT_INITIALIZED;
    }
    if (!policy_is_valid(policy)) {
        return VM_RESULT_INVALID_POLICY;
    }
    manager->replacement_policy = policy;
    return VM_RESULT_OK;
}

VMResult virtual_memory_get_replacement_policy(
    const VirtualMemoryManager *manager,
    VMReplacementPolicy *policy)
{
    if (manager == NULL || policy == NULL) {
        return VM_RESULT_INVALID_ARGUMENT;
    }
    if (!manager_is_initialized(manager)) {
        return VM_RESULT_NOT_INITIALIZED;
    }
    *policy = manager->replacement_policy;
    return VM_RESULT_OK;
}

static size_t select_trace_victim(const VMTraceFrame *frames,
                                  size_t frame_count,
                                  VMReplacementPolicy policy,
                                  const uint16_t *references,
                                  size_t reference_count,
                                  size_t next_reference)
{
    size_t frame_index;
    size_t victim = SIZE_MAX;
    uint64_t oldest = UINT64_MAX;
    size_t farthest = 0;

    for (frame_index = 0; frame_index < frame_count; frame_index++) {
        uint64_t order;
        if (policy == VM_REPLACEMENT_OPTIMAL) {
            size_t future;
            size_t next_use = SIZE_MAX;
            for (future = next_reference; future < reference_count; future++) {
                if ((uint16_t)frames[frame_index].page_number
                    == references[future]) {
                    next_use = future;
                    break;
                }
            }
            if (next_use == SIZE_MAX) {
                return frame_index;
            }
            if (next_use > farthest) {
                farthest = next_use;
                victim = frame_index;
            }
        } else {
            order = policy == VM_REPLACEMENT_FIFO
                ? frames[frame_index].load_sequence
                : frames[frame_index].last_access_sequence;
            if (order < oldest) {
                oldest = order;
                victim = frame_index;
            }
        }
    }
    return victim;
}

VMResult virtual_memory_simulate_trace(
    const VirtualMemoryManager *manager,
    ProcessId pid,
    const uint16_t *page_references,
    size_t reference_count,
    VMReplacementPolicy policy,
    VMTraceResult *result)
{
    VMTraceFrame frames[SHADOW_VM_MAX_FRAME_COUNT];
    VMTraceResult calculated;
    size_t frame_index;
    size_t reference;
    VMResult status;

    if (manager == NULL || result == NULL) {
        return VM_RESULT_INVALID_ARGUMENT;
    }
    if (page_references == NULL) {
        return VM_RESULT_INVALID_ARGUMENT;
    }
    if (reference_count == 0
        || reference_count > SHADOW_VM_MAX_TRACE_REFERENCES) {
        return VM_RESULT_INVALID_TRACE;
    }
    status = virtual_memory_check_integrity(manager);
    if (status != VM_RESULT_OK) {
        return status;
    }
    status = validate_active_process(manager, pid);
    if (status != VM_RESULT_OK) {
        return status;
    }
    if (find_space(manager, pid) == NULL) {
        return VM_RESULT_ADDRESS_SPACE_NOT_FOUND;
    }
    if (!policy_is_valid(policy)) {
        return VM_RESULT_INVALID_POLICY;
    }
    for (reference = 0; reference < reference_count; reference++) {
        if (page_references[reference] >= SHADOW_VM_PAGES_PER_PROCESS) {
            return VM_RESULT_ADDRESS_OUT_OF_RANGE;
        }
    }

    memset(frames, 0, sizeof(frames));
    memset(&calculated, 0, sizeof(calculated));
    calculated.reference_count = reference_count;
    calculated.frame_count = manager->frame_count;
    for (frame_index = 0; frame_index < manager->frame_count; frame_index++) {
        frames[frame_index].page_number = -1;
        calculated.final_frame_pages[frame_index] = -1;
    }
    for (reference = 0; reference < reference_count; reference++) {
        size_t current;
        size_t selected = SIZE_MAX;
        uint16_t page = page_references[reference];
        for (current = 0; current < manager->frame_count; current++) {
            if (frames[current].page_number == (int32_t)page) {
                selected = current;
                break;
            }
        }
        if (selected != SIZE_MAX) {
            calculated.hits++;
            frames[selected].last_access_sequence = reference + 1;
            continue;
        }

        calculated.page_faults++;
        for (current = 0; current < manager->frame_count; current++) {
            if (frames[current].page_number < 0) {
                selected = current;
                break;
            }
        }
        if (selected == SIZE_MAX) {
            selected = select_trace_victim(
                frames, manager->frame_count, policy, page_references,
                reference_count, reference + 1);
            if (selected == SIZE_MAX) {
                return VM_RESULT_CORRUPT;
            }
            calculated.evictions++;
        }
        frames[selected].page_number = (int32_t)page;
        frames[selected].load_sequence = reference + 1;
        frames[selected].last_access_sequence = reference + 1;
    }
    for (frame_index = 0; frame_index < manager->frame_count; frame_index++) {
        calculated.final_frame_pages[frame_index] =
            frames[frame_index].page_number;
    }
    *result = calculated;
    return VM_RESULT_OK;
}

VMResult virtual_memory_get_statistics(const VirtualMemoryManager *manager,
                                       VMStatistics *statistics)
{
    VMStatistics calculated = {0};
    size_t index;
    VMResult result;

    if (manager == NULL || statistics == NULL) {
        return VM_RESULT_INVALID_ARGUMENT;
    }
    result = virtual_memory_check_integrity(manager);
    if (result != VM_RESULT_OK) {
        return result;
    }
    calculated.frame_count = manager->frame_count;
    calculated.accesses = manager->accesses;
    calculated.hits = manager->hits;
    calculated.page_faults = manager->page_faults;
    calculated.evictions = manager->evictions;
    for (index = 0; index < SHADOW_PROCESS_CAPACITY; index++) {
        if (manager->address_spaces[index].occupied) {
            calculated.address_spaces++;
        }
    }
    for (index = 0; index < manager->frame_count; index++) {
        if (manager->frames[index].occupied) {
            calculated.resident_pages++;
        } else {
            calculated.free_frames++;
        }
    }
    if (calculated.accesses > 0) {
        calculated.hit_rate_percent =
            (double)calculated.hits / (double)calculated.accesses * 100.0;
    }
    *statistics = calculated;
    return VM_RESULT_OK;
}

const char *virtual_memory_policy_name(VMReplacementPolicy policy)
{
    switch (policy) {
    case VM_REPLACEMENT_FIFO:
        return "FIFO";
    case VM_REPLACEMENT_LRU:
        return "LRU";
    case VM_REPLACEMENT_OPTIMAL:
        return "Optimal (trace only)";
    default:
        return "Unknown";
    }
}

const char *virtual_memory_result_name(VMResult result)
{
    switch (result) {
    case VM_RESULT_OK:
        return "success";
    case VM_RESULT_INVALID_ARGUMENT:
        return "invalid virtual-memory argument";
    case VM_RESULT_NOT_INITIALIZED:
        return "virtual-memory manager is not initialized";
    case VM_RESULT_ALREADY_INITIALIZED:
        return "virtual-memory manager is already initialized";
    case VM_RESULT_INVALID_PID:
        return "PID must be positive";
    case VM_RESULT_PROCESS_NOT_FOUND:
        return "process ID was not found";
    case VM_RESULT_PROCESS_TERMINATED:
        return "terminated processes have no virtual address space";
    case VM_RESULT_ADDRESS_SPACE_TABLE_FULL:
        return "virtual address-space table is full";
    case VM_RESULT_ADDRESS_SPACE_NOT_FOUND:
        return "process has no virtual address space";
    case VM_RESULT_ADDRESS_SPACE_EXISTS:
        return "process already has a virtual address space";
    case VM_RESULT_ADDRESS_OUT_OF_RANGE:
        return "virtual address or page number is outside the address space";
    case VM_RESULT_PAGE_NOT_RESIDENT:
        return "virtual page is not resident; access it to handle a page fault";
    case VM_RESULT_LOOKAHEAD_REQUIRED:
        return "Optimal replacement requires a complete reference trace";
    case VM_RESULT_INVALID_POLICY:
        return "invalid page-replacement policy";
    case VM_RESULT_INVALID_ACCESS_MODE:
        return "invalid virtual-memory access mode";
    case VM_RESULT_INVALID_TRACE:
        return "invalid page-reference trace";
    case VM_RESULT_SEQUENCE_OVERFLOW:
        return "virtual-memory access sequence is exhausted";
    case VM_RESULT_CORRUPT:
        return "virtual-memory mapping integrity check failed";
    default:
        return "unknown virtual-memory error";
    }
}
