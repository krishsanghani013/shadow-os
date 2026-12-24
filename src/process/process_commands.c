#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "logger.h"
#include "memory_manager.h"
#include "process_commands.h"
#include "process_manager.h"

static int process_command_handler(ShellCommandContext *context, int argc,
                                   char *const argv[]);

static const ShellCommandDefinition process_command = {
    {
        "process",
        "Manage simulated processes",
        "process [list|create|inspect|terminate|suspend|resume|stats|states]",
        0,
        5
    },
    process_command_handler
};

int process_commands_register(ShellCommandRegistry *registry)
{
    return shell_command_register(registry, &process_command);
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

static void print_manager_error(ProcessResult result)
{
    printf("Error: %s.\n", process_result_name(result));
}

static void log_invalid_command_arguments(void)
{
    logger_write(LOG_LEVEL_WARNING, "Invalid process command arguments");
}

static void print_process_list(const ProcessManager *manager)
{
    ProcessStatistics statistics;
    size_t index;

    process_manager_get_statistics(manager, &statistics);
    if (statistics.total_records == 0) {
        puts("No process records.");
        return;
    }

    puts("PID          NAME                             STATE       PRIORITY "
         "BURST      REMAINING  MEMORY");
    puts("------------ -------------------------------- ----------- -------- "
         "---------- ---------- --------");
    for (index = 0; index < statistics.total_records; index++) {
        const ProcessControlBlock *process =
            process_manager_record_at(manager, index);
        if (process != NULL) {
            printf("%-12" PRIu32 " %-32s %-11s %-8" PRIu32 " %-10" PRIu32
                   " %-10" PRIu32 " %" PRIu32 " KB\n",
                   process->pid, process->name,
                   process_state_name(process->state), process->priority,
                   process->cpu_burst_time, process->remaining_cpu_time,
                   process->memory_requirement_kb);
        }
    }
}

static void print_timestamp(const char *label, time_t timestamp)
{
    struct tm *local_time;
    char formatted[32];

    if (timestamp == 0) {
        printf("%s: unavailable\n", label);
        return;
    }
    local_time = localtime(&timestamp);
    if (local_time == NULL
        || strftime(formatted, sizeof(formatted), "%Y-%m-%d %H:%M:%S",
                    local_time) == 0) {
        printf("%s: unavailable\n", label);
        return;
    }
    printf("%s: %s\n", label, formatted);
}

static void print_process_inspection(const ProcessControlBlock *process)
{
    printf("Process PID: %" PRIu32 "\n", process->pid);
    printf("Name: %s\n", process->name);
    printf("State: %s\n", process_state_name(process->state));
    printf("Priority: %" PRIu32 "\n", process->priority);
    printf("CPU burst: %" PRIu32 " units\n", process->cpu_burst_time);
    printf("Remaining CPU time: %" PRIu32 " units\n",
           process->remaining_cpu_time);
    printf("Memory requirement: %" PRIu32 " KB\n",
           process->memory_requirement_kb);
    printf("Arrival time: %" PRIu64 " ms after manager startup\n",
           process->arrival_time_ms);
    printf("Accumulated running time: %" PRIu64 " ms\n",
           process->execution_time_ms);
    print_timestamp("Created", process->creation_timestamp);
    if (process->state == PROCESS_STATE_TERMINATED) {
        printf("Exit code: %d\n", process->exit_code);
        printf("Termination reason: %s\n", process->termination_reason);
        print_timestamp("Terminated", process->termination_timestamp);
    }
}

static void print_process_statistics(const ProcessManager *manager)
{
    ProcessStatistics statistics;

    process_manager_get_statistics(manager, &statistics);
    puts("Process table statistics:");
    printf("  Total records: %u\n", (unsigned)statistics.total_records);
    printf("  Active processes: %u\n",
           (unsigned)statistics.active_processes);
    printf("  Ready: %u\n", (unsigned)statistics.ready_processes);
    printf("  Running: %u\n", (unsigned)statistics.running_processes);
    printf("  Waiting: %u\n", (unsigned)statistics.waiting_processes);
    printf("  Suspended: %u\n", (unsigned)statistics.suspended_processes);
    printf("  Terminated: %u\n", (unsigned)statistics.terminated_processes);
    printf("  Available slots: %u\n", (unsigned)statistics.available_slots);
    printf("  Reclaimable terminated slots: %u\n",
           (unsigned)statistics.reclaimable_terminated_slots);
}

static void print_process_states(void)
{
    puts("Process states and legal transitions:");
    puts("  NEW         -> READY");
    puts("  READY       -> RUNNING, SUSPENDED, TERMINATED");
    puts("  RUNNING     -> WAITING, TERMINATED");
    puts("  WAITING     -> READY, SUSPENDED, TERMINATED");
    puts("  SUSPENDED   -> its previous READY or WAITING state");
    puts("  TERMINATED  -> no transitions");
}

static int create_process(ShellCommandContext *context, int argc,
                          char *const argv[])
{
    uint32_t priority;
    uint32_t burst;
    uint32_t memory;
    ProcessId pid;
    ProcessResult result;

    if (argc != 6 || !parse_unsigned(argv[3], &priority)
        || !parse_unsigned(argv[4], &burst)
        || !parse_unsigned(argv[5], &memory)) {
        fputs("Error: usage: process create <name> <priority> <burst> "
              "<memory_kb>\n", stderr);
        log_invalid_command_arguments();
        return 0;
    }

    result = process_manager_create(context->process_manager, argv[2],
                                    priority, burst, memory, &pid);
    if (result != PROCESS_RESULT_OK) {
        print_manager_error(result);
        return 0;
    }
    printf("Created process '%s' with PID %" PRIu32 ".\n", argv[2], pid);
    return 1;
}

static int operate_on_pid(ShellCommandContext *context, const char *operation,
                          const char *pid_text)
{
    ProcessId pid;
    ProcessResult result;
    MemoryResult memory_result;
    MemoryStatistics memory_statistics;
    const char *completed_action;

    if (!parse_pid(pid_text, &pid)) {
        fputs("Error: PID must be a positive 32-bit integer.\n", stderr);
        log_invalid_command_arguments();
        return 0;
    }

    if (strcmp(operation, "inspect") == 0) {
        const ProcessControlBlock *process =
            process_manager_find(context->process_manager, pid);
        if (process == NULL) {
            print_manager_error(PROCESS_RESULT_NOT_FOUND);
            return 0;
        }
        print_process_inspection(process);
        return 1;
    }
    if (strcmp(operation, "terminate") == 0) {
        if (context->memory_manager == NULL
            || memory_manager_get_statistics(context->memory_manager,
                                             &memory_statistics)
                   != MEMORY_RESULT_OK) {
            fputs("Error: memory manager is unavailable; process was not "
                  "terminated.\n", stderr);
            return 0;
        }
        result = process_manager_terminate(context->process_manager, pid, 0,
                                           "terminated by user");
        if (result != PROCESS_RESULT_OK) {
            print_manager_error(result);
            return 0;
        }
        if (memory_manager_find_allocation(context->memory_manager, pid)
            != NULL) {
            memory_result = memory_manager_free(context->memory_manager, pid);
            if (memory_result != MEMORY_RESULT_OK) {
                fprintf(stderr,
                        "Error: process terminated but memory release failed: "
                        "%s.\n",
                        memory_result_name(memory_result));
                logger_write(LOG_LEVEL_ERROR,
                             "Memory release failed after process termination");
                return 0;
            }
            logger_write(LOG_LEVEL_INFO,
                         "Process memory released on termination");
        }
        printf("Process PID %" PRIu32 " terminated successfully.\n", pid);
        return 1;
    } else if (strcmp(operation, "suspend") == 0) {
        result = process_manager_suspend(context->process_manager, pid);
        completed_action = "suspended";
    } else {
        result = process_manager_resume(context->process_manager, pid);
        completed_action = "resumed";
    }
    if (result != PROCESS_RESULT_OK) {
        print_manager_error(result);
        return 0;
    }
    printf("Process PID %" PRIu32 " %s successfully.\n", pid,
           completed_action);
    return 1;
}

static int process_command_handler(ShellCommandContext *context, int argc,
                                   char *const argv[])
{
    if (context == NULL || context->process_manager == NULL) {
        fputs("Error: process manager is unavailable.\n", stderr);
        return 0;
    }
    if (argc == 1) {
        puts("SHADOW OS process management");
        puts("Processes are simulated records, not Windows processes or "
             "threads.");
        puts("Use 'process list' or 'help process' for commands.");
        return 1;
    }
    if (strcmp(argv[1], "list") == 0 && argc == 2) {
        print_process_list(context->process_manager);
        return 1;
    }
    if (strcmp(argv[1], "create") == 0) {
        return create_process(context, argc, argv);
    }
    if ((strcmp(argv[1], "inspect") == 0
         || strcmp(argv[1], "terminate") == 0
         || strcmp(argv[1], "suspend") == 0
         || strcmp(argv[1], "resume") == 0)
        && argc == 3) {
        return operate_on_pid(context, argv[1], argv[2]);
    }
    if (strcmp(argv[1], "stats") == 0 && argc == 2) {
        print_process_statistics(context->process_manager);
        return 1;
    }
    if (strcmp(argv[1], "states") == 0 && argc == 2) {
        print_process_states();
        return 1;
    }

    fputs("Error: invalid process command. Use 'help process'.\n", stderr);
    log_invalid_command_arguments();
    return 0;
}
