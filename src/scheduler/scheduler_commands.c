#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "logger.h"
#include "scheduler.h"
#include "scheduler_commands.h"

#define SCHEDULER_DEFAULT_QUANTUM 4
#define STRINGIFY_INNER(value) #value
#define STRINGIFY(value) STRINGIFY_INNER(value)

static int scheduler_command_handler(ShellCommandContext *context, int argc,
                                     char *const argv[]);

static const ShellCommandDefinition scheduler_command = {
    {
        "scheduler",
        "Run and inspect discrete-event CPU scheduling simulations",
        "scheduler [help|run <algorithm>|compare|result]",
        0,
        3
    },
    scheduler_command_handler
};

int scheduler_commands_register(ShellCommandRegistry *registry)
{
    return shell_command_register(registry, &scheduler_command);
}

static int parse_quantum(const char *text, uint32_t *quantum)
{
    char *end;
    unsigned long long parsed;

    if (text == NULL || quantum == NULL || text[0] < '0' || text[0] > '9') {
        return 0;
    }
    errno = 0;
    parsed = strtoull(text, &end, 10);
    if (errno == ERANGE || end == text || *end != '\0' || parsed == 0
        || parsed > UINT32_MAX) {
        return 0;
    }
    *quantum = (uint32_t)parsed;
    return 1;
}

static void print_scheduler_error(SchedulerStatus status)
{
    printf("Error: %s.\n", scheduler_status_name(status));
    logger_write(LOG_LEVEL_WARNING, "Scheduler operation failed");
}

static int parse_algorithm(const char *name, SchedulerAlgorithm *algorithm)
{
    if (strcmp(name, "fcfs") == 0) {
        *algorithm = SCHEDULER_ALGORITHM_FCFS;
    } else if (strcmp(name, "sjf") == 0) {
        *algorithm = SCHEDULER_ALGORITHM_SJF;
    } else if (strcmp(name, "priority") == 0) {
        *algorithm = SCHEDULER_ALGORITHM_PRIORITY;
    } else if (strcmp(name, "rr") == 0) {
        *algorithm = SCHEDULER_ALGORITHM_ROUND_ROBIN;
    } else {
        return 0;
    }
    return 1;
}

static void print_comparison_summary(const SchedulerResult *result)
{
    printf("%-12s avg_wait=%8.2f avg_turnaround=%8.2f avg_response=%8.2f "
           "utilization=%6.2f%% throughput=%.6f\n",
           scheduler_algorithm_name(result->algorithm),
           result->average_waiting_time, result->average_turnaround_time,
           result->average_response_time, result->cpu_utilization_percent,
           result->throughput);
}

static int run_comparison(ShellCommandContext *context)
{
    static const SchedulerAlgorithm algorithms[] = {
        SCHEDULER_ALGORITHM_FCFS,
        SCHEDULER_ALGORITHM_SJF,
        SCHEDULER_ALGORITHM_PRIORITY,
        SCHEDULER_ALGORITHM_ROUND_ROBIN
    };
    SchedulerInputProcess snapshot[SHADOW_PROCESS_CAPACITY];
    SchedulerResult results[sizeof(algorithms) / sizeof(algorithms[0])] = {0};
    size_t process_count;
    size_t index;
    SchedulerStatus status;

    status = scheduler_snapshot_ready(context->process_manager, snapshot,
                                      SHADOW_PROCESS_CAPACITY, &process_count);
    if (status != SCHEDULER_RESULT_OK) {
        print_scheduler_error(status);
        return 0;
    }

    puts("Algorithm comparison (same READY-process snapshot):");
    puts("Round Robin comparison quantum: " STRINGIFY(SCHEDULER_DEFAULT_QUANTUM));
    for (index = 0; index < sizeof(algorithms) / sizeof(algorithms[0]);
         index++) {
        uint32_t quantum = algorithms[index] == SCHEDULER_ALGORITHM_ROUND_ROBIN
            ? SCHEDULER_DEFAULT_QUANTUM
            : 0;
        status = scheduler_run_workload(snapshot, process_count,
                                        algorithms[index], quantum,
                                        &results[index]);
        if (status != SCHEDULER_RESULT_OK) {
            size_t cleanup;
            for (cleanup = 0;
                 cleanup < sizeof(results) / sizeof(results[0]); cleanup++) {
                scheduler_result_clear(&results[cleanup]);
            }
            print_scheduler_error(status);
            return 0;
        }
        print_comparison_summary(&results[index]);
    }
    for (index = 0; index < sizeof(results) / sizeof(results[0]); index++) {
        scheduler_result_clear(&results[index]);
    }
    logger_write(LOG_LEVEL_INFO, "Scheduler comparison completed");
    return 1;
}

static int scheduler_command_handler(ShellCommandContext *context, int argc,
                                     char *const argv[])
{
    SchedulerAlgorithm algorithm;
    uint32_t quantum = 0;
    SchedulerStatus status;

    if (context == NULL || context->process_manager == NULL
        || context->scheduler == NULL) {
        fputs("Error: scheduler subsystem is unavailable.\n", stderr);
        return 0;
    }

    if (argc == 1 || (argc == 2 && strcmp(argv[1], "help") == 0)) {
        puts("Scheduler commands:");
        puts("  scheduler run fcfs");
        puts("  scheduler run sjf");
        puts("  scheduler run priority (lower number means higher priority)");
        puts("  scheduler run rr <positive quantum>");
        puts("  scheduler compare (Round Robin comparison quantum: 4)");
        puts("  Scheduler time is logical milliseconds; READY snapshot arrivals"
             " start at 0");
        puts("  Bursts and quantum use simulated milliseconds.");
        puts("  Direct workloads may specify future logical arrivals.");
        puts("  scheduler result");
        return 1;
    }
    if (argc == 2 && strcmp(argv[1], "result") == 0) {
        if (!context->scheduler->has_result) {
            puts("No scheduler result is available.");
            return 1;
        }
        scheduler_print_result(&context->scheduler->last_result, stdout);
        return 1;
    }
    if (argc == 2 && strcmp(argv[1], "compare") == 0) {
        return run_comparison(context);
    }
    if (strcmp(argv[1], "run") == 0 && argc >= 3 && argc <= 4) {
        if (!parse_algorithm(argv[2], &algorithm)) {
            fputs("Error: algorithm must be fcfs, sjf, priority, or rr.\n",
                  stderr);
            return 0;
        }
        if (algorithm == SCHEDULER_ALGORITHM_ROUND_ROBIN) {
            if (argc != 4 || !parse_quantum(argv[3], &quantum)) {
                fputs("Error: usage: scheduler run rr <positive quantum>\n",
                      stderr);
                return 0;
            }
        } else if (argc != 3) {
            fputs("Error: this algorithm does not accept a quantum.\n", stderr);
            return 0;
        }

        status = scheduler_run_and_store(context->scheduler,
                                         context->process_manager, algorithm,
                                         quantum);
        if (status != SCHEDULER_RESULT_OK) {
            print_scheduler_error(status);
            return 0;
        }
        logger_write(LOG_LEVEL_INFO, "Scheduler simulation completed");
        scheduler_print_result(&context->scheduler->last_result, stdout);
        return 1;
    }

    fputs("Error: invalid scheduler command. Use 'scheduler help'.\n", stderr);
    return 0;
}
