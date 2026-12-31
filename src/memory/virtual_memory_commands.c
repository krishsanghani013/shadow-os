#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "logger.h"
#include "virtual_memory.h"
#include "virtual_memory_commands.h"

static int virtual_memory_command_handler(ShellCommandContext *context,
                                          int argc,
                                          char *const argv[]);

static const ShellCommandDefinition virtual_memory_command = {
    {
        "vm",
        "Inspect and simulate per-process virtual memory",
        "vm [help|info|space|table|frames|translate|access|strategy|simulate|stats]",
        0,
        SHADOW_MAX_ARGUMENTS - 1
    },
    virtual_memory_command_handler
};

int virtual_memory_commands_register(ShellCommandRegistry *registry)
{
    return shell_command_register(registry, &virtual_memory_command);
}

static int parse_unsigned(const char *text, uint32_t *value)
{
    char *end;
    unsigned long long parsed;

    if (text == NULL || value == NULL || text[0] < '0' || text[0] > '9') {
        return 0;
    }
    errno = 0;
    parsed = strtoull(text, &end, 10);
    if (errno == ERANGE || end == text || *end != '\0'
        || parsed > UINT32_MAX) {
        return 0;
    }
    *value = (uint32_t)parsed;
    return 1;
}

static int parse_pid(const char *text, ProcessId *pid)
{
    uint32_t parsed;

    if (!parse_unsigned(text, &parsed) || parsed == 0) {
        return 0;
    }
    *pid = (ProcessId)parsed;
    return 1;
}

static void print_vm_error(VMResult result)
{
    fprintf(stderr, "Error: %s.\n", virtual_memory_result_name(result));
}

static int require_pid(int argc, char *const argv[], ProcessId *pid,
                      const char *usage)
{
    if (argc < 3 || !parse_pid(argv[2], pid)) {
        fprintf(stderr, "Error: usage: %s\n", usage);
        return 0;
    }
    return 1;
}

static int print_info(const VirtualMemoryManager *manager)
{
    VMStatistics statistics;
    VMReplacementPolicy policy;
    VMResult result =
        virtual_memory_get_statistics(manager, &statistics);

    if (result != VM_RESULT_OK) {
        print_vm_error(result);
        return 0;
    }
    result = virtual_memory_get_replacement_policy(manager, &policy);
    if (result != VM_RESULT_OK) {
        print_vm_error(result);
        return 0;
    }
    puts("SHADOW OS simulated virtual memory");
    printf("Page size: %" PRIu32 " bytes\n", SHADOW_VM_PAGE_SIZE_BYTES);
    printf("Per-process address space: %" PRIu32 " bytes (%u pages)\n",
           SHADOW_VM_ADDRESS_SPACE_BYTES, SHADOW_VM_PAGES_PER_PROCESS);
    printf("Paging frames: %zu (%zu bytes)\n", statistics.frame_count,
           statistics.frame_count * (size_t)SHADOW_VM_PAGE_SIZE_BYTES);
    printf("Replacement policy: %s\n",
           virtual_memory_policy_name(policy));
    puts("Paging frames are a simulated pool, separate from the contiguous "
         "memory pool.");
    return 1;
}

static int print_stats(const VirtualMemoryManager *manager)
{
    VMStatistics statistics;
    VMResult result =
        virtual_memory_get_statistics(manager, &statistics);

    if (result != VM_RESULT_OK) {
        print_vm_error(result);
        return 0;
    }
    puts("Virtual-memory statistics:");
    printf("  Address spaces: %zu\n", statistics.address_spaces);
    printf("  Frames: %zu\n", statistics.frame_count);
    printf("  Free frames: %zu\n", statistics.free_frames);
    printf("  Resident pages: %zu\n", statistics.resident_pages);
    printf("  Accesses: %" PRIu64 "\n", statistics.accesses);
    printf("  Hits: %" PRIu64 "\n", statistics.hits);
    printf("  Page faults: %" PRIu64 "\n", statistics.page_faults);
    printf("  Evictions: %" PRIu64 "\n", statistics.evictions);
    printf("  Hit rate: %.2f%%\n", statistics.hit_rate_percent);
    return 1;
}

static int print_space(const VirtualMemoryManager *manager,
                       ProcessId pid,
                       int argc)
{
    VMAddressSpaceInfo info;
    VMResult result;

    if (argc != 3) {
        fputs("Error: usage: vm space <pid>\n", stderr);
        return 0;
    }
    result = virtual_memory_get_address_space_info(manager, pid, &info);
    if (result != VM_RESULT_OK) {
        print_vm_error(result);
        return 0;
    }
    printf("Virtual address space for PID %" PRIu32 ":\n", pid);
    printf("  Capacity: %" PRIu32 " bytes\n",
           SHADOW_VM_ADDRESS_SPACE_BYTES);
    printf("  Pages backed: %zu\n", info.backed_pages);
    printf("  Pages resident: %zu\n", info.resident_pages);
    return 1;
}

static int print_page_table(const VirtualMemoryManager *manager,
                            ProcessId pid,
                            int argc)
{
    uint16_t page;
    int printed = 0;
    VMAddressSpaceInfo info;
    VMResult result;

    if (argc != 3) {
        fputs("Error: usage: vm table <pid>\n", stderr);
        return 0;
    }
    result = virtual_memory_get_address_space_info(manager, pid, &info);
    if (result != VM_RESULT_OK) {
        print_vm_error(result);
        return 0;
    }
    printf("Page table for PID %" PRIu32 " (page | state | frame):\n", pid);
    for (page = 0; page < SHADOW_VM_PAGES_PER_PROCESS; page++) {
        VMPageTableEntry entry;
        result = virtual_memory_get_page_table_entry(manager, pid, page,
                                                     &entry);
        if (result != VM_RESULT_OK) {
            print_vm_error(result);
            return 0;
        }
        if (!entry.backed) {
            continue;
        }
        printf("  %u | %s | ", (unsigned)page,
               entry.present ? "RESIDENT" : "BACKED");
        if (entry.present) {
            printf("%u\n", (unsigned)entry.frame_index);
        } else {
            puts("-");
        }
        printed = 1;
    }
    if (!printed) {
        puts("  No pages have been accessed.");
    }
    return 1;
}

static int print_frames(const VirtualMemoryManager *manager, int argc)
{
    VMStatistics statistics;
    size_t frame;
    VMResult result;

    if (argc != 2) {
        fputs("Error: usage: vm frames\n", stderr);
        return 0;
    }
    result = virtual_memory_get_statistics(manager, &statistics);
    if (result != VM_RESULT_OK) {
        print_vm_error(result);
        return 0;
    }
    puts("Frame PID Page");
    puts("----------------");
    for (frame = 0; frame < statistics.frame_count; frame++) {
        VMFrameInfo info;
        result = virtual_memory_get_frame_info(manager, frame, &info);
        if (result != VM_RESULT_OK) {
            print_vm_error(result);
            return 0;
        }
        if (info.occupied) {
            printf("%-5zu %-3" PRIu32 " %u\n", frame, info.pid,
                   (unsigned)info.page_number);
        } else {
            printf("%-5zu -   -\n", frame);
        }
    }
    return 1;
}

static int translate_address(const VirtualMemoryManager *manager,
                             int argc,
                             char *const argv[])
{
    ProcessId pid;
    uint32_t virtual_address;
    uint32_t physical_address;
    VMResult result;

    if (argc != 4 || !parse_pid(argv[2], &pid)
        || !parse_unsigned(argv[3], &virtual_address)) {
        fputs("Error: usage: vm translate <pid> <virtual_address>\n", stderr);
        return 0;
    }
    result = virtual_memory_translate(manager, pid, virtual_address,
                                      &physical_address);
    if (result != VM_RESULT_OK) {
        print_vm_error(result);
        return 0;
    }
    printf("PID %" PRIu32 " virtual address %" PRIu32
           " -> physical address %" PRIu32 "\n",
           pid, virtual_address, physical_address);
    return 1;
}

static int access_address(VirtualMemoryManager *manager,
                          int argc,
                          char *const argv[])
{
    ProcessId pid;
    uint32_t virtual_address;
    uint32_t physical_address;
    VMAccessMode mode = VM_ACCESS_READ;
    VMStatistics before;
    VMStatistics after;
    VMResult result;

    if ((argc != 4 && argc != 5) || !parse_pid(argv[2], &pid)
        || !parse_unsigned(argv[3], &virtual_address)) {
        fputs("Error: usage: vm access <pid> <virtual_address> [read|write]\n",
              stderr);
        return 0;
    }
    if (argc == 5) {
        if (strcmp(argv[4], "read") == 0) {
            mode = VM_ACCESS_READ;
        } else if (strcmp(argv[4], "write") == 0) {
            mode = VM_ACCESS_WRITE;
        } else {
            fputs("Error: access mode must be read or write.\n", stderr);
            return 0;
        }
    }
    result = virtual_memory_get_statistics(manager, &before);
    if (result != VM_RESULT_OK) {
        print_vm_error(result);
        return 0;
    }
    result = virtual_memory_access(manager, pid, virtual_address, mode,
                                   &physical_address);
    if (result != VM_RESULT_OK) {
        print_vm_error(result);
        return 0;
    }
    result = virtual_memory_get_statistics(manager, &after);
    if (result != VM_RESULT_OK) {
        print_vm_error(result);
        return 0;
    }
    printf("PID %" PRIu32 " %s virtual address %" PRIu32
           " -> physical address %" PRIu32 " (%s)\n",
           pid, mode == VM_ACCESS_READ ? "read" : "write", virtual_address,
           physical_address,
           after.page_faults > before.page_faults ? "page fault" : "hit");
    logger_write(LOG_LEVEL_INFO, "Virtual-memory access simulated");
    return 1;
}

static int set_strategy(VirtualMemoryManager *manager,
                        int argc,
                        char *const argv[])
{
    VMReplacementPolicy policy;
    VMResult result;

    if (argc != 3) {
        fputs("Error: usage: vm strategy <fifo|lru|optimal>\n", stderr);
        return 0;
    }
    if (strcmp(argv[2], "fifo") == 0) {
        policy = VM_REPLACEMENT_FIFO;
    } else if (strcmp(argv[2], "lru") == 0) {
        policy = VM_REPLACEMENT_LRU;
    } else if (strcmp(argv[2], "optimal") == 0) {
        policy = VM_REPLACEMENT_OPTIMAL;
    } else {
        fputs("Error: policy must be fifo, lru, or optimal.\n", stderr);
        return 0;
    }
    result = virtual_memory_set_replacement_policy(manager, policy);
    if (result != VM_RESULT_OK) {
        print_vm_error(result);
        return 0;
    }
    printf("Virtual-memory replacement policy set to %s.\n",
           virtual_memory_policy_name(policy));
    return 1;
}

static int simulate_trace(const VirtualMemoryManager *manager,
                          int argc,
                          char *const argv[])
{
    ProcessId pid;
    uint16_t pages[SHADOW_VM_MAX_TRACE_REFERENCES];
    VMReplacementPolicy policy;
    VMTraceResult result;
    uint32_t parsed_page;
    size_t count;
    size_t index;
    VMResult status;

    if (argc < 4 || !parse_pid(argv[2], &pid)
        || (size_t)(argc - 3) > SHADOW_VM_MAX_TRACE_REFERENCES) {
        fputs("Error: usage: vm simulate <pid> <page_number>...\n", stderr);
        return 0;
    }
    count = (size_t)(argc - 3);
    if (virtual_memory_get_replacement_policy(manager, &policy)
        != VM_RESULT_OK) {
        print_vm_error(VM_RESULT_NOT_INITIALIZED);
        return 0;
    }
    for (index = 0; index < count; index++) {
        if (!parse_unsigned(argv[index + 3], &parsed_page)
            || parsed_page >= SHADOW_VM_PAGES_PER_PROCESS) {
            fputs("Error: trace references must be page numbers from 0 to 255.\n",
                  stderr);
            return 0;
        }
        pages[index] = (uint16_t)parsed_page;
    }
    status = virtual_memory_simulate_trace(manager, pid, pages, count, policy,
                                           &result);
    if (status != VM_RESULT_OK) {
        print_vm_error(status);
        return 0;
    }
    printf("%s isolated trace for PID %" PRIu32 ":\n",
           virtual_memory_policy_name(policy), pid);
    printf("  References:");
    for (index = 0; index < count; index++) {
        printf(" %u", (unsigned)pages[index]);
    }
    printf("\n  Hits: %" PRIu64 "\n  Page faults: %" PRIu64
           "\n  Evictions: %" PRIu64 "\n",
           result.hits, result.page_faults, result.evictions);
    puts("  Final frame contents (frame: page):");
    for (index = 0; index < result.frame_count; index++) {
        if (result.final_frame_pages[index] >= 0) {
            printf("    %zu: %" PRId32 "\n", index,
                   result.final_frame_pages[index]);
        } else {
            printf("    %zu: free\n", index);
        }
    }
    return 1;
}

static int virtual_memory_command_handler(ShellCommandContext *context,
                                          int argc,
                                          char *const argv[])
{
    VirtualMemoryManager *manager;
    ProcessId pid;

    if (context == NULL || context->virtual_memory_manager == NULL) {
        fputs("Error: virtual-memory subsystem is unavailable.\n", stderr);
        return 0;
    }
    manager = context->virtual_memory_manager;
    if (argc == 1 || (argc == 2 && strcmp(argv[1], "info") == 0)) {
        return print_info(manager);
    }
    if (argc == 2 && strcmp(argv[1], "help") == 0) {
        puts("Virtual-memory commands:");
        puts("  vm info | stats | frames");
        puts("  vm space <pid> | table <pid>");
        puts("  vm translate <pid> <virtual_address>");
        puts("  vm access <pid> <virtual_address> [read|write]");
        puts("  vm strategy <fifo|lru|optimal>");
        puts("  vm simulate <pid> <page_number>...");
        puts("Trace page numbers are decimal, zero-based, and separated by spaces.");
        puts("Optimal is available only for isolated trace simulation.");
        return 1;
    }
    if (argc == 2 && strcmp(argv[1], "stats") == 0) {
        return print_stats(manager);
    }
    if (argc == 2 && strcmp(argv[1], "frames") == 0) {
        return print_frames(manager, argc);
    }
    if (argc >= 2 && strcmp(argv[1], "space") == 0) {
        if (!require_pid(argc, argv, &pid, "vm space <pid>")) {
            return 0;
        }
        return print_space(manager, pid, argc);
    }
    if (argc >= 2 && strcmp(argv[1], "table") == 0) {
        if (!require_pid(argc, argv, &pid, "vm table <pid>")) {
            return 0;
        }
        return print_page_table(manager, pid, argc);
    }
    if (argc >= 2 && strcmp(argv[1], "translate") == 0) {
        return translate_address(manager, argc, argv);
    }
    if (argc >= 2 && strcmp(argv[1], "access") == 0) {
        return access_address(manager, argc, argv);
    }
    if (argc >= 2 && strcmp(argv[1], "strategy") == 0) {
        return set_strategy(manager, argc, argv);
    }
    if (argc >= 2 && strcmp(argv[1], "simulate") == 0) {
        return simulate_trace(manager, argc, argv);
    }
    fputs("Error: invalid virtual-memory command. Use 'vm help'.\n", stderr);
    return 0;
}
