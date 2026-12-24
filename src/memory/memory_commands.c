#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "logger.h"
#include "memory_commands.h"
#include "memory_manager.h"

static int memory_command_handler(ShellCommandContext *context, int argc,
                                  char *const argv[]);

static const ShellCommandDefinition memory_command = {
    {
        "memory",
        "Inspect and manage simulated physical memory",
        "memory [help|info|map|stats|allocate|free|strategy|allocations]",
        0,
        3
    },
    memory_command_handler
};

int memory_commands_register(ShellCommandRegistry *registry)
{
    return shell_command_register(registry, &memory_command);
}

static int parse_unsigned_64(const char *text, uint64_t *value)
{
    char *end;
    unsigned long long parsed;

    if (text == NULL || value == NULL || text[0] < '0' || text[0] > '9') {
        return 0;
    }
    errno = 0;
    parsed = strtoull(text, &end, 10);
    if (errno == ERANGE || end == text || *end != '\0') {
        return 0;
    }
    *value = (uint64_t)parsed;
    return 1;
}

static int parse_pid(const char *text, ProcessId *pid)
{
    uint64_t parsed;

    if (!parse_unsigned_64(text, &parsed) || parsed == 0
        || parsed > UINT32_MAX) {
        return 0;
    }
    *pid = (ProcessId)parsed;
    return 1;
}

static void print_memory_error(MemoryResult result)
{
    fprintf(stderr, "Error: %s.\n", memory_result_name(result));
}

static MemoryResult get_statistics(ShellCommandContext *context,
                                   MemoryStatistics *statistics)
{
    if (context == NULL || context->memory_manager == NULL) {
        return MEMORY_RESULT_INVALID_ARGUMENT;
    }
    return memory_manager_get_statistics(context->memory_manager, statistics);
}

static int print_overview(ShellCommandContext *context)
{
    MemoryStatistics statistics;
    MemoryAllocationStrategy strategy;
    MemoryResult result = get_statistics(context, &statistics);

    if (result != MEMORY_RESULT_OK) {
        print_memory_error(result);
        return 0;
    }
    result = memory_manager_get_strategy(context->memory_manager, &strategy);
    if (result != MEMORY_RESULT_OK) {
        print_memory_error(result);
        return 0;
    }
    puts("SHADOW OS simulated contiguous memory");
    printf("Capacity: %" PRIu64 " KB\n", statistics.total_memory_kb);
    printf("Available: %" PRIu64 " KB\n", statistics.free_memory_kb);
    printf("Allocation strategy: %s\n", memory_strategy_name(strategy));
    return 1;
}

static int print_info(ShellCommandContext *context)
{
    MemoryStatistics statistics;
    MemoryResult result = get_statistics(context, &statistics);

    if (result != MEMORY_RESULT_OK) {
        print_memory_error(result);
        return 0;
    }
    puts("Simulated physical memory:");
    printf("  Total: %" PRIu64 " KB\n", statistics.total_memory_kb);
    printf("  Allocated: %" PRIu64 " KB\n",
           statistics.allocated_memory_kb);
    printf("  Available: %" PRIu64 " KB\n", statistics.free_memory_kb);
    return 1;
}

static int print_statistics(ShellCommandContext *context)
{
    MemoryStatistics statistics;
    MemoryResult result = get_statistics(context, &statistics);

    if (result != MEMORY_RESULT_OK) {
        print_memory_error(result);
        return 0;
    }
    puts("Memory allocation statistics:");
    printf("  Total memory: %" PRIu64 " KB\n", statistics.total_memory_kb);
    printf("  Allocated memory: %" PRIu64 " KB\n",
           statistics.allocated_memory_kb);
    printf("  Free memory: %" PRIu64 " KB\n", statistics.free_memory_kb);
    printf("  Active allocations: %zu\n", statistics.active_allocations);
    printf("  Free blocks: %zu\n", statistics.free_block_count);
    printf("  Largest free block: %" PRIu64 " KB\n",
           statistics.largest_free_block_kb);
    printf("  Smallest free block: %" PRIu64 " KB\n",
           statistics.smallest_free_block_kb);
    printf("  External fragmentation: %.2f%%\n",
           statistics.external_fragmentation_percent);
    return 1;
}

static int print_memory_map(ShellCommandContext *context)
{
    size_t count;
    size_t index;

    if (context == NULL || context->memory_manager == NULL) {
        print_memory_error(MEMORY_RESULT_INVALID_ARGUMENT);
        return 0;
    }
    {
        MemoryResult integrity =
            memory_manager_check_integrity(context->memory_manager);
        if (integrity != MEMORY_RESULT_OK) {
            print_memory_error(integrity);
            return 0;
        }
    }
    count = memory_manager_region_count(context->memory_manager);
    if (count == 0) {
        print_memory_error(MEMORY_RESULT_NOT_INITIALIZED);
        return 0;
    }
    puts("SHADOW OS MEMORY MAP");
    puts("Address range [start,end)   Size        Status       PID");
    puts("----------------------------------------------------------");
    for (index = 0; index < count; index++) {
        MemoryRegion region;
        MemoryResult result = memory_manager_region_at(
            context->memory_manager, index, &region);
        if (result != MEMORY_RESULT_OK) {
            print_memory_error(result);
            return 0;
        }
        printf("%" PRIu64 " KB - %" PRIu64 " KB   %" PRIu64
               " KB   %-11s ",
               region.start_kb, region.start_kb + region.size_kb,
               region.size_kb, region.is_allocated ? "ALLOCATED" : "FREE");
        if (region.is_allocated) {
            printf("%" PRIu32 "\n", region.pid);
        } else {
            puts("-");
        }
    }
    return 1;
}

static int print_allocations(ShellCommandContext *context)
{
    MemoryStatistics statistics;
    MemoryResult result;
    size_t count;
    size_t index;

    if (context == NULL || context->memory_manager == NULL) {
        print_memory_error(MEMORY_RESULT_INVALID_ARGUMENT);
        return 0;
    }
    result = memory_manager_get_statistics(context->memory_manager,
                                           &statistics);
    if (result != MEMORY_RESULT_OK) {
        print_memory_error(result);
        return 0;
    }
    count = statistics.active_allocations;
    if (count == 0) {
        puts("No active memory allocations.");
        return 1;
    }
    puts("PID          Start          Size");
    puts("----------------------------------------");
    for (index = 0; index < count; index++) {
        const MemoryAllocation *allocation =
            memory_manager_allocation_at(context->memory_manager, index);
        if (allocation == NULL) {
            print_memory_error(MEMORY_RESULT_CORRUPT);
            return 0;
        }
        printf("%-12" PRIu32 " %-14" PRIu64 " %" PRIu64 " KB\n",
               allocation->pid, allocation->start_kb, allocation->size_kb);
    }
    return 1;
}

static int allocate_memory(ShellCommandContext *context, int argc,
                           char *const argv[])
{
    ProcessId pid;
    uint64_t size_kb;
    uint64_t start_kb;
    MemoryResult result;

    if (argc != 4 || !parse_pid(argv[2], &pid)
        || !parse_unsigned_64(argv[3], &size_kb)) {
        fputs("Error: usage: memory allocate <pid> <size_kb>\n", stderr);
        return 0;
    }
    result = memory_manager_allocate(context->memory_manager,
                                     context->process_manager, pid, size_kb,
                                     &start_kb);
    if (result != MEMORY_RESULT_OK) {
        print_memory_error(result);
        return 0;
    }
    printf("Allocated %" PRIu64 " KB to PID %" PRIu32 " at %" PRIu64
           " KB.\n",
           size_kb, pid, start_kb);
    logger_write(LOG_LEVEL_INFO, "Simulated memory allocated to process");
    return 1;
}

static int free_memory(ShellCommandContext *context, int argc,
                       char *const argv[])
{
    ProcessId pid;
    MemoryResult result;

    if (argc != 3 || !parse_pid(argv[2], &pid)) {
        fputs("Error: usage: memory free <pid>\n", stderr);
        return 0;
    }
    result = memory_manager_free(context->memory_manager, pid);
    if (result != MEMORY_RESULT_OK) {
        print_memory_error(result);
        return 0;
    }
    printf("Released memory allocation for PID %" PRIu32 ".\n", pid);
    logger_write(LOG_LEVEL_INFO, "Simulated memory released from process");
    return 1;
}

static int set_strategy(ShellCommandContext *context, int argc,
                        char *const argv[])
{
    MemoryAllocationStrategy strategy;
    MemoryResult result;

    if (argc != 3) {
        fputs("Error: usage: memory strategy <first|best|worst>\n", stderr);
        return 0;
    }
    if (strcmp(argv[2], "first") == 0) {
        strategy = MEMORY_STRATEGY_FIRST_FIT;
    } else if (strcmp(argv[2], "best") == 0) {
        strategy = MEMORY_STRATEGY_BEST_FIT;
    } else if (strcmp(argv[2], "worst") == 0) {
        strategy = MEMORY_STRATEGY_WORST_FIT;
    } else {
        fputs("Error: strategy must be first, best, or worst.\n", stderr);
        return 0;
    }
    result = memory_manager_set_strategy(context->memory_manager, strategy);
    if (result != MEMORY_RESULT_OK) {
        print_memory_error(result);
        return 0;
    }
    printf("Memory allocation strategy set to %s.\n",
           memory_strategy_name(strategy));
    logger_write(LOG_LEVEL_INFO, "Memory allocation strategy changed");
    return 1;
}

static int memory_command_handler(ShellCommandContext *context, int argc,
                                  char *const argv[])
{
    if (context == NULL || context->memory_manager == NULL
        || context->process_manager == NULL) {
        fputs("Error: memory subsystem is unavailable.\n", stderr);
        return 0;
    }
    if (argc == 1) {
        return print_overview(context);
    }
    if (argc == 2 && strcmp(argv[1], "help") == 0) {
        puts("Memory commands:");
        puts("  memory info | map | stats | allocations");
        puts("  memory allocate <pid> <size_kb>");
        puts("  memory free <pid>");
        puts("  memory strategy <first|best|worst>");
        return 1;
    }
    if (argc == 2 && strcmp(argv[1], "info") == 0) {
        return print_info(context);
    }
    if (argc == 2 && strcmp(argv[1], "map") == 0) {
        return print_memory_map(context);
    }
    if (argc == 2 && strcmp(argv[1], "stats") == 0) {
        return print_statistics(context);
    }
    if (argc == 2 && strcmp(argv[1], "allocations") == 0) {
        return print_allocations(context);
    }
    if (argc >= 2 && strcmp(argv[1], "allocate") == 0) {
        return allocate_memory(context, argc, argv);
    }
    if (argc >= 2 && strcmp(argv[1], "free") == 0) {
        return free_memory(context, argc, argv);
    }
    if (argc >= 2 && strcmp(argv[1], "strategy") == 0) {
        return set_strategy(context, argc, argv);
    }

    fputs("Error: invalid memory command. Use 'memory help'.\n", stderr);
    return 0;
}
