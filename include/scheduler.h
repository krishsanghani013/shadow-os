#ifndef SHADOW_SCHEDULER_H
#define SHADOW_SCHEDULER_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "process_manager.h"

typedef enum {
    SCHEDULER_ALGORITHM_FCFS = 0,
    SCHEDULER_ALGORITHM_SJF,
    SCHEDULER_ALGORITHM_PRIORITY,
    SCHEDULER_ALGORITHM_ROUND_ROBIN
} SchedulerAlgorithm;

typedef enum {
    SCHEDULER_RESULT_OK = 0,
    SCHEDULER_RESULT_INVALID_ARGUMENT,
    SCHEDULER_RESULT_NO_ELIGIBLE_PROCESSES,
    SCHEDULER_RESULT_INVALID_QUANTUM,
    SCHEDULER_RESULT_INVALID_WORKLOAD,
    SCHEDULER_RESULT_ALLOCATION_FAILED,
    SCHEDULER_RESULT_TIME_OVERFLOW
} SchedulerStatus;

typedef struct {
    ProcessId pid;
    char name[SHADOW_PROCESS_NAME_CAPACITY];
    /*
     * Logical scheduler milliseconds are independent of manager timestamps.
     * Snapshot processes start at zero; direct workloads may specify future
     * arrivals. Bursts and Round Robin quantum use simulated milliseconds.
     */
    uint64_t logical_arrival_time;
    uint32_t cpu_burst_time;
    uint32_t priority;
} SchedulerInputProcess;

typedef struct {
    ProcessId pid;
    char name[SHADOW_PROCESS_NAME_CAPACITY];
    uint64_t logical_arrival_time;
    uint32_t original_cpu_burst;
    uint32_t remaining_cpu_burst;
    uint32_t priority;
    uint64_t first_start_time;
    uint64_t completion_time;
    uint64_t waiting_time;
    uint64_t turnaround_time;
    uint64_t response_time;
    int has_started;
} ScheduledProcess;

typedef struct {
    ProcessId pid;
    uint64_t start_time;
    uint64_t end_time;
    int is_idle;
} SchedulerSegment;

typedef struct {
    SchedulerAlgorithm algorithm;
    uint32_t quantum;
    ScheduledProcess *processes;
    size_t process_count;
    SchedulerSegment *segments;
    size_t segment_count;
    double average_waiting_time;
    double average_turnaround_time;
    double average_response_time;
    uint64_t total_elapsed_time;
    uint64_t cpu_busy_time;
    uint64_t cpu_idle_time;
    double cpu_utilization_percent;
    double throughput;
} SchedulerResult;

typedef struct Scheduler {
    SchedulerResult last_result;
    int has_result;
} Scheduler;

void scheduler_initialize(Scheduler *scheduler);
void scheduler_destroy(Scheduler *scheduler);
/* Zero-initialize a result before its first scheduler_run call. */
void scheduler_result_clear(SchedulerResult *result);
SchedulerStatus scheduler_snapshot_ready(const ProcessManager *manager,
                                         SchedulerInputProcess *buffer,
                                         size_t capacity,
                                         size_t *process_count);
SchedulerStatus scheduler_run(const ProcessManager *manager,
                              SchedulerAlgorithm algorithm,
                              uint32_t quantum,
                              SchedulerResult *result);
SchedulerStatus scheduler_run_workload(
    const SchedulerInputProcess *workload,
    size_t process_count,
    SchedulerAlgorithm algorithm,
    uint32_t quantum,
    SchedulerResult *result);
SchedulerStatus scheduler_run_and_store(Scheduler *scheduler,
                                        const ProcessManager *manager,
                                        SchedulerAlgorithm algorithm,
                                        uint32_t quantum);
const char *scheduler_algorithm_name(SchedulerAlgorithm algorithm);
const char *scheduler_status_name(SchedulerStatus status);
void scheduler_print_result(const SchedulerResult *result, FILE *output);

#endif
