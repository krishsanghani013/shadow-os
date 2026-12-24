#include <stdio.h>
#include <string.h>
#include <time.h>

#include "scheduler.h"

static int fail(const char *message)
{
    fprintf(stderr, "Scheduler test failed: %s\n", message);
    return 1;
}

static int wait_for_host_time_ms(unsigned int milliseconds)
{
    clock_t start = clock();
    clock_t required = (clock_t)(((double)CLOCKS_PER_SEC * milliseconds)
                                 / 1000.0);

    if (start == (clock_t)-1) {
        return 0;
    }
    if (required < 1) {
        required = 1;
    }
    while ((clock() - start) < required) {
        if (clock() == (clock_t)-1) {
            return 0;
        }
    }
    return 1;
}

static int segment_is(const SchedulerResult *result, size_t index,
                      ProcessId pid, uint64_t start, uint64_t end, int idle)
{
    const SchedulerSegment *segment;

    if (index >= result->segment_count) {
        return 0;
    }
    segment = &result->segments[index];
    return segment->pid == pid && segment->start_time == start
        && segment->end_time == end && segment->is_idle == idle;
}

static int test_fcfs_and_metrics(void)
{
    SchedulerInputProcess workload[] = {
        {2, "second", 2, 3, 5},
        {3, "third", 8, 2, 4},
        {1, "first", 0, 4, 8}
    };
    SchedulerResult result = {0};
    SchedulerInputProcess tie_workload[] = {
        {9, "later-pid", 0, 1, 0},
        {7, "lower-pid", 0, 2, 0},
        {10, "later-arrival", 1, 1, 0}
    };
    SchedulerResult tie_result = {0};
    const ScheduledProcess *first;
    const ScheduledProcess *second;
    const ScheduledProcess *third;

    if (scheduler_run_workload(workload, 3, SCHEDULER_ALGORITHM_FCFS, 0,
                               &result) != SCHEDULER_RESULT_OK) {
        return fail("FCFS simulation");
    }
    if (result.segment_count != 4
        || !segment_is(&result, 0, 1, 0, 4, 0)
        || !segment_is(&result, 1, 2, 4, 7, 0)
        || !segment_is(&result, 2, 0, 7, 8, 1)
        || !segment_is(&result, 3, 3, 8, 10, 0)) {
        scheduler_result_clear(&result);
        return fail("FCFS arrival ordering and idle segment");
    }

    first = &result.processes[0];
    second = &result.processes[1];
    third = &result.processes[2];
    if (first->pid != 1 || first->first_start_time != 0
        || first->completion_time != 4 || first->turnaround_time != 4
        || first->waiting_time != 0 || first->response_time != 0
        || second->pid != 2 || second->completion_time != 7
        || second->turnaround_time != 5 || second->waiting_time != 2
        || second->response_time != 2 || third->pid != 3
        || third->completion_time != 10 || third->turnaround_time != 2
        || third->waiting_time != 0 || third->response_time != 0) {
        scheduler_result_clear(&result);
        return fail("FCFS per-process metrics");
    }
    if (result.total_elapsed_time != 10 || result.cpu_busy_time != 9
        || result.cpu_idle_time != 1
        || result.cpu_utilization_percent < 89.99
        || result.cpu_utilization_percent > 90.01
        || result.throughput < 0.299 || result.throughput > 0.301
        || result.average_waiting_time < 0.66
        || result.average_waiting_time > 0.67
        || result.average_turnaround_time < 3.66
        || result.average_turnaround_time > 3.67
        || result.average_response_time < 0.66
        || result.average_response_time > 0.67) {
        scheduler_result_clear(&result);
        return fail("FCFS averages, elapsed time, utilization, throughput");
    }
    scheduler_result_clear(&result);

    if (scheduler_run_workload(tie_workload, 3, SCHEDULER_ALGORITHM_FCFS, 0,
                               &tie_result) != SCHEDULER_RESULT_OK
        || tie_result.segment_count != 3
        || !segment_is(&tie_result, 0, 7, 0, 2, 0)
        || !segment_is(&tie_result, 1, 9, 2, 3, 0)
        || !segment_is(&tie_result, 2, 10, 3, 4, 0)) {
        scheduler_result_clear(&tie_result);
        return fail("FCFS equal-arrival PID tie-break");
    }
    scheduler_result_clear(&tie_result);
    return 0;
}

static int test_sjf_choice_and_ties(void)
{
    SchedulerInputProcess workload[] = {
        {4, "long", 0, 7, 0},
        {3, "tie-high-pid", 1, 2, 0},
        {1, "tie-low-pid", 1, 2, 0},
        {2, "shortest", 1, 1, 0}
    };
    SchedulerResult result = {0};

    if (scheduler_run_workload(workload, 4, SCHEDULER_ALGORITHM_SJF, 0,
                               &result) != SCHEDULER_RESULT_OK) {
        return fail("SJF simulation");
    }
    if (result.segment_count != 4
        || !segment_is(&result, 0, 4, 0, 7, 0)
        || !segment_is(&result, 1, 2, 7, 8, 0)
        || !segment_is(&result, 2, 1, 8, 10, 0)
        || !segment_is(&result, 3, 3, 10, 12, 0)
        || result.processes[0].pid != 4
        || result.processes[0].waiting_time != 0
        || result.processes[0].turnaround_time != 7
        || result.processes[0].response_time != 0
        || result.processes[1].pid != 1
        || result.processes[1].waiting_time != 7
        || result.processes[1].turnaround_time != 9
        || result.processes[1].response_time != 7
        || result.processes[2].pid != 2
        || result.processes[2].waiting_time != 6
        || result.processes[2].turnaround_time != 7
        || result.processes[2].response_time != 6
        || result.processes[3].pid != 3
        || result.processes[3].waiting_time != 9
        || result.processes[3].turnaround_time != 11
        || result.processes[3].response_time != 9
        || result.average_waiting_time != 5.5
        || result.average_turnaround_time != 8.5
        || result.average_response_time != 5.5
        || result.cpu_busy_time != 12 || result.cpu_idle_time != 0
        || result.total_elapsed_time != 12
        || result.cpu_utilization_percent != 100.0
        || result.throughput < 0.333 || result.throughput > 0.334) {
        scheduler_result_clear(&result);
        return fail("SJF selection, arrival eligibility, and PID tie-break");
    }
    scheduler_result_clear(&result);
    return 0;
}

static int test_priority_ordering(void)
{
    SchedulerInputProcess workload[] = {
        {1, "low-priority", 0, 3, 4},
        {3, "tie-larger-pid", 0, 4, 1},
        {2, "tie-lower-pid", 0, 2, 1},
        {4, "later-high", 2, 1, 0}
    };
    SchedulerResult result = {0};

    if (scheduler_run_workload(workload, 4, SCHEDULER_ALGORITHM_PRIORITY, 0,
                               &result) != SCHEDULER_RESULT_OK) {
        return fail("priority simulation");
    }
    if (result.segment_count != 4
        || !segment_is(&result, 0, 2, 0, 2, 0)
        || !segment_is(&result, 1, 4, 2, 3, 0)
        || !segment_is(&result, 2, 3, 3, 7, 0)
        || !segment_is(&result, 3, 1, 7, 10, 0)
        || result.processes[0].pid != 1
        || result.processes[0].response_time != 7
        || result.processes[0].waiting_time != 7
        || result.processes[0].turnaround_time != 10
        || result.processes[1].pid != 2
        || result.processes[1].waiting_time != 0
        || result.processes[1].turnaround_time != 2
        || result.processes[1].response_time != 0
        || result.processes[2].pid != 3
        || result.processes[2].waiting_time != 3
        || result.processes[2].turnaround_time != 7
        || result.processes[2].response_time != 3
        || result.processes[3].pid != 4
        || result.processes[3].waiting_time != 0
        || result.processes[3].turnaround_time != 1
        || result.processes[3].response_time != 0
        || result.average_waiting_time != 2.5
        || result.average_turnaround_time != 5.0
        || result.average_response_time != 2.5
        || result.cpu_busy_time != 10 || result.cpu_idle_time != 0
        || result.total_elapsed_time != 10
        || result.cpu_utilization_percent != 100.0
        || result.throughput < 0.399 || result.throughput > 0.401) {
        scheduler_result_clear(&result);
        return fail("priority value, arrival, and PID tie-breaks");
    }
    scheduler_result_clear(&result);
    return 0;
}

static int test_round_robin_arrivals_queue_and_metrics(void)
{
    SchedulerInputProcess workload[] = {
        {1, "first", 0, 5, 0},
        {3, "arrived-higher-pid", 1, 2, 0},
        {2, "arrived-lower-pid", 1, 1, 0}
    };
    SchedulerResult result = {0};

    if (scheduler_run_workload(workload, 3, SCHEDULER_ALGORITHM_ROUND_ROBIN,
                               3, &result) != SCHEDULER_RESULT_OK) {
        return fail("Round Robin simulation");
    }
    if (result.segment_count != 4
        || !segment_is(&result, 0, 1, 0, 3, 0)
        || !segment_is(&result, 1, 2, 3, 4, 0)
        || !segment_is(&result, 2, 3, 4, 6, 0)
        || !segment_is(&result, 3, 1, 6, 8, 0)
        || result.processes[0].pid != 1
        || result.processes[0].completion_time != 8
        || result.processes[0].waiting_time != 3
        || result.processes[0].response_time != 0
        || result.processes[1].pid != 2
        || result.processes[1].completion_time != 4
        || result.processes[1].waiting_time != 2
        || result.processes[1].response_time != 2
        || result.processes[2].pid != 3
        || result.processes[2].completion_time != 6
        || result.processes[2].waiting_time != 3
        || result.processes[2].response_time != 3
        || result.cpu_busy_time != 8 || result.cpu_idle_time != 0
        || result.total_elapsed_time != 8
        || result.average_waiting_time < 2.66
        || result.average_waiting_time > 2.67
        || result.average_turnaround_time < 5.33
        || result.average_turnaround_time > 5.34
        || result.average_response_time < 1.66
        || result.average_response_time > 1.67
        || result.cpu_utilization_percent != 100.0
        || result.throughput != 0.375) {
        scheduler_result_clear(&result);
        return fail("RR arrivals precede current-process requeue and metrics");
    }
    scheduler_result_clear(&result);
    return 0;
}

static int test_round_robin_idle_and_individual_segments(void)
{
    SchedulerInputProcess workload[] = {
        {8, "one", 5, 3, 0},
        {9, "two", 10, 2, 0}
    };
    SchedulerResult result = {0};

    if (scheduler_run_workload(workload, 2, SCHEDULER_ALGORITHM_ROUND_ROBIN,
                               1, &result) != SCHEDULER_RESULT_OK) {
        return fail("Round Robin idle simulation");
    }
    if (result.segment_count != 7
        || !segment_is(&result, 0, 0, 0, 5, 1)
        || !segment_is(&result, 1, 8, 5, 6, 0)
        || !segment_is(&result, 2, 8, 6, 7, 0)
        || !segment_is(&result, 3, 8, 7, 8, 0)
        || !segment_is(&result, 4, 0, 8, 10, 1)
        || !segment_is(&result, 5, 9, 10, 11, 0)
        || !segment_is(&result, 6, 9, 11, 12, 0)
        || result.cpu_busy_time != 5 || result.cpu_idle_time != 7
        || result.total_elapsed_time != 12
        || result.cpu_utilization_percent < 41.66
        || result.cpu_utilization_percent > 41.67
        || result.processes[0].pid != 8
        || result.processes[0].waiting_time != 0
        || result.processes[0].turnaround_time != 3
        || result.processes[0].response_time != 0
        || result.processes[1].pid != 9
        || result.processes[1].waiting_time != 0
        || result.processes[1].turnaround_time != 2
        || result.processes[1].response_time != 0
        || result.average_waiting_time != 0.0
        || result.average_turnaround_time != 2.5
        || result.average_response_time != 0.0
        || result.throughput < 0.166 || result.throughput > 0.167) {
        scheduler_result_clear(&result);
        return fail("RR idle periods and separate time-slice segments");
    }

    {
        FILE *chart = tmpfile();
        char output[512];
        size_t bytes;
        if (chart == NULL) {
            scheduler_result_clear(&result);
            return fail("create temporary Gantt output");
        }
        scheduler_print_result(&result, chart);
        rewind(chart);
        bytes = fread(output, 1, sizeof(output) - 1, chart);
        output[bytes] = '\0';
        fclose(chart);
        if (strstr(output, "0 | IDLE | 5") == NULL
            || strstr(output, "5 | PID 8 | 6") == NULL
            || strstr(output, "6 | PID 8 | 7") == NULL
            || strstr(output, "8 | IDLE | 10") == NULL) {
            scheduler_result_clear(&result);
            return fail("Gantt chart preserves exact separate segments");
        }
    }
    scheduler_result_clear(&result);
    return 0;
}

static int same_result(const SchedulerResult *left,
                       const SchedulerResult *right)
{
    size_t index;

    if (left->algorithm != right->algorithm
        || left->quantum != right->quantum
        || left->process_count != right->process_count
        || left->segment_count != right->segment_count
        || left->total_elapsed_time != right->total_elapsed_time
        || left->cpu_busy_time != right->cpu_busy_time
        || left->cpu_idle_time != right->cpu_idle_time
        || left->cpu_utilization_percent != right->cpu_utilization_percent
        || left->throughput != right->throughput
        || left->average_waiting_time != right->average_waiting_time
        || left->average_turnaround_time != right->average_turnaround_time
        || left->average_response_time != right->average_response_time) {
        return 0;
    }
    for (index = 0; index < left->segment_count; index++) {
        const SchedulerSegment *a = &left->segments[index];
        const SchedulerSegment *b = &right->segments[index];
        if (a->pid != b->pid || a->start_time != b->start_time
            || a->end_time != b->end_time || a->is_idle != b->is_idle) {
            return 0;
        }
    }
    for (index = 0; index < left->process_count; index++) {
        const ScheduledProcess *a = &left->processes[index];
        const ScheduledProcess *b = &right->processes[index];
        if (a->pid != b->pid
            || a->logical_arrival_time != b->logical_arrival_time
            || a->original_cpu_burst != b->original_cpu_burst
            || a->remaining_cpu_burst != b->remaining_cpu_burst
            || a->first_start_time != b->first_start_time
            || a->completion_time != b->completion_time
            || a->waiting_time != b->waiting_time
            || a->turnaround_time != b->turnaround_time
            || a->response_time != b->response_time) {
            return 0;
        }
    }
    return 1;
}

static int test_validation_determinism_and_result_storage(void)
{
    SchedulerInputProcess workload[] = {
        {5, "a", 0, 7, 3},
        {6, "b", 2, 2, 1}
    };
    SchedulerInputProcess original[2];
    SchedulerResult first = {0};
    SchedulerResult second = {0};
    SchedulerStatus status;

    memcpy(original, workload, sizeof(workload));
    if (scheduler_run_workload(NULL, 0, SCHEDULER_ALGORITHM_FCFS, 0,
                               &first)
            != SCHEDULER_RESULT_NO_ELIGIBLE_PROCESSES
        || scheduler_run_workload(workload, 2,
                                  SCHEDULER_ALGORITHM_ROUND_ROBIN, 0, &first)
               != SCHEDULER_RESULT_INVALID_QUANTUM
        || scheduler_run_workload(workload, 2, (SchedulerAlgorithm)99, 0,
                                  &first)
               != SCHEDULER_RESULT_INVALID_ARGUMENT) {
        return fail("empty workload and algorithm validation");
    }
    status = scheduler_run_workload(workload, 2,
                                    SCHEDULER_ALGORITHM_ROUND_ROBIN, 2,
                                    &first);
    if (status != SCHEDULER_RESULT_OK
        || scheduler_run_workload(workload, 2,
                                  SCHEDULER_ALGORITHM_ROUND_ROBIN, 2, &second)
               != SCHEDULER_RESULT_OK
        || !same_result(&first, &second)
        || original[0].pid != workload[0].pid
        || strcmp(original[0].name, workload[0].name) != 0
        || original[0].logical_arrival_time
               != workload[0].logical_arrival_time
        || original[0].cpu_burst_time != workload[0].cpu_burst_time
        || original[0].priority != workload[0].priority
        || original[1].pid != workload[1].pid
        || strcmp(original[1].name, workload[1].name) != 0
        || original[1].logical_arrival_time
               != workload[1].logical_arrival_time
        || original[1].cpu_burst_time != workload[1].cpu_burst_time
        || original[1].priority != workload[1].priority) {
        scheduler_result_clear(&first);
        scheduler_result_clear(&second);
        return fail("deterministic isolated simulations do not edit workload");
    }
    scheduler_result_clear(&first);
    scheduler_result_clear(&second);
    return 0;
}

static int test_process_manager_snapshot_integrity(void)
{
    ProcessManager manager;
    ProcessId ready_pid;
    ProcessId suspended_pid;
    ProcessId terminated_pid;
    SchedulerResult result = {0};
    const ProcessControlBlock *ready;

    if (process_manager_initialize(&manager) != PROCESS_RESULT_OK
        || process_manager_create(&manager, "ready", 2, 9, 16, &ready_pid)
               != PROCESS_RESULT_OK
        || process_manager_create(&manager, "suspended", 2, 3, 16,
                                  &suspended_pid)
               != PROCESS_RESULT_OK
        || process_manager_create(&manager, "terminated", 2, 1, 16,
                                  &terminated_pid)
               != PROCESS_RESULT_OK
        || process_manager_suspend(&manager, suspended_pid)
               != PROCESS_RESULT_OK
        || process_manager_terminate(&manager, terminated_pid, 0, "test")
               != PROCESS_RESULT_OK) {
        return fail("manager snapshot setup");
    }

    ready = process_manager_find(&manager, ready_pid);
    if (ready == NULL
        || scheduler_run(&manager, SCHEDULER_ALGORITHM_FCFS, 0, &result)
               != SCHEDULER_RESULT_OK
        || result.process_count != 1 || result.processes[0].pid != ready_pid
        || result.processes[0].logical_arrival_time != 0
        || result.processes[0].original_cpu_burst != ready->cpu_burst_time
        || process_manager_find(&manager, ready_pid)->state
               != PROCESS_STATE_READY
        || process_manager_find(&manager, ready_pid)->cpu_burst_time != 9
        || process_manager_find(&manager, ready_pid)->remaining_cpu_time != 9
        || process_manager_find(&manager, suspended_pid)->state
               != PROCESS_STATE_SUSPENDED
        || process_manager_find(&manager, terminated_pid)->state
               != PROCESS_STATE_TERMINATED) {
        scheduler_result_clear(&result);
        return fail("READY-only scheduler snapshot preserves live records");
    }
    scheduler_result_clear(&result);

    if (process_manager_suspend(&manager, ready_pid) != PROCESS_RESULT_OK
        || scheduler_run(&manager, SCHEDULER_ALGORITHM_FCFS, 0, &result)
               != SCHEDULER_RESULT_NO_ELIGIBLE_PROCESSES) {
        process_manager_shutdown(&manager);
        return fail("no eligible READY processes");
    }
    process_manager_shutdown(&manager);
    return 0;
}

static int test_logical_arrivals_for_ready_snapshot(void)
{
    static const SchedulerAlgorithm algorithms[] = {
        SCHEDULER_ALGORITHM_FCFS,
        SCHEDULER_ALGORITHM_SJF,
        SCHEDULER_ALGORITHM_PRIORITY,
        SCHEDULER_ALGORITHM_ROUND_ROBIN
    };
    ProcessManager manager;
    ProcessId first_pid;
    ProcessId second_pid;
    ProcessId third_pid;
    const ProcessControlBlock *first;
    const ProcessControlBlock *second;
    const ProcessControlBlock *third;
    uint64_t first_arrival_ms;
    uint64_t second_arrival_ms;
    uint64_t third_arrival_ms;
    SchedulerInputProcess snapshot[SHADOW_PROCESS_CAPACITY];
    size_t snapshot_count = 0;
    SchedulerResult result = {0};
    size_t index;

    if (process_manager_initialize(&manager) != PROCESS_RESULT_OK) {
        return fail("initialize manager for logical-arrival test");
    }
    if (process_manager_create(&manager, "first", 4, 3, 16, &first_pid)
               != PROCESS_RESULT_OK
        || !wait_for_host_time_ms(40)
        || process_manager_create(&manager, "second", 1, 2, 16, &second_pid)
               != PROCESS_RESULT_OK
        || !wait_for_host_time_ms(40)
        || process_manager_create(&manager, "third", 2, 1, 16, &third_pid)
               != PROCESS_RESULT_OK) {
        process_manager_shutdown(&manager);
        return fail("create processes at distinct host times");
    }

    first = process_manager_find(&manager, first_pid);
    second = process_manager_find(&manager, second_pid);
    third = process_manager_find(&manager, third_pid);
    if (first == NULL || second == NULL || third == NULL
        || first->arrival_time_ms == second->arrival_time_ms
        || second->arrival_time_ms == third->arrival_time_ms
        || first->arrival_time_ms == third->arrival_time_ms) {
        process_manager_shutdown(&manager);
        return fail("manager stores distinct creation arrival timestamps");
    }
    first_arrival_ms = first->arrival_time_ms;
    second_arrival_ms = second->arrival_time_ms;
    third_arrival_ms = third->arrival_time_ms;
    if (scheduler_snapshot_ready(&manager, snapshot,
                                 SHADOW_PROCESS_CAPACITY, &snapshot_count)
            != SCHEDULER_RESULT_OK
        || snapshot_count != 3
        || snapshot[0].logical_arrival_time != 0
        || snapshot[1].logical_arrival_time != 0
        || snapshot[2].logical_arrival_time != 0) {
        process_manager_shutdown(&manager);
        return fail("READY snapshot assigns zero logical arrivals");
    }

    for (index = 0; index < sizeof(algorithms) / sizeof(algorithms[0]);
         index++) {
        uint32_t quantum = algorithms[index] == SCHEDULER_ALGORITHM_ROUND_ROBIN
            ? 2
            : 0;
        size_t process_index;

        if (scheduler_run(&manager, algorithms[index], quantum, &result)
                != SCHEDULER_RESULT_OK
            || result.process_count != 3 || result.segment_count == 0
            || result.segments[0].is_idle
            || result.segments[0].start_time != 0
            || result.cpu_idle_time != 0
            || result.cpu_busy_time != 6
            || result.total_elapsed_time != 6
            || result.cpu_utilization_percent != 100.0
            || result.throughput < 0.499 || result.throughput > 0.501) {
            scheduler_result_clear(&result);
            process_manager_shutdown(&manager);
            return fail("algorithms begin READY snapshots at logical time zero");
        }
        for (process_index = 0; process_index < result.process_count;
             process_index++) {
            const ScheduledProcess *process =
                &result.processes[process_index];
            if (process->logical_arrival_time != 0
                || process->turnaround_time != process->completion_time
                || process->waiting_time
                       != process->turnaround_time
                              - process->original_cpu_burst
                || process->response_time != process->first_start_time) {
                scheduler_result_clear(&result);
                process_manager_shutdown(&manager);
                return fail("logical-arrival metrics are consistent");
            }
        }
        scheduler_result_clear(&result);
    }

    first = process_manager_find(&manager, first_pid);
    second = process_manager_find(&manager, second_pid);
    third = process_manager_find(&manager, third_pid);
    if (first == NULL || second == NULL
        || first->arrival_time_ms != first_arrival_ms
        || second->arrival_time_ms != second_arrival_ms
        || third == NULL || third->arrival_time_ms != third_arrival_ms) {
        process_manager_shutdown(&manager);
        return fail("scheduling preserves original manager timestamps");
    }
    if (first->state != PROCESS_STATE_READY || first->cpu_burst_time != 3
        || first->remaining_cpu_time != 3
        || second->state != PROCESS_STATE_READY || second->cpu_burst_time != 2
        || second->remaining_cpu_time != 2
        || third->state != PROCESS_STATE_READY || third->cpu_burst_time != 1
        || third->remaining_cpu_time != 1) {
        process_manager_shutdown(&manager);
        return fail("scheduling preserves live READY states and bursts");
    }
    process_manager_shutdown(&manager);
    return 0;
}

static int test_independent_comparison_workloads(void)
{
    SchedulerInputProcess snapshot[] = {
        {11, "one", 0, 6, 2},
        {12, "two", 2, 3, 1},
        {13, "three", 2, 1, 3}
    };
    SchedulerResult original_fcfs = {0};
    SchedulerResult compared[4] = {0};
    SchedulerResult repeated_fcfs = {0};
    static const SchedulerAlgorithm algorithms[] = {
        SCHEDULER_ALGORITHM_FCFS,
        SCHEDULER_ALGORITHM_SJF,
        SCHEDULER_ALGORITHM_PRIORITY,
        SCHEDULER_ALGORITHM_ROUND_ROBIN
    };
    size_t index;

    if (scheduler_run_workload(snapshot, 3, SCHEDULER_ALGORITHM_FCFS, 0,
                               &original_fcfs) != SCHEDULER_RESULT_OK) {
        return fail("comparison baseline");
    }
    for (index = 0; index < 4; index++) {
        uint32_t quantum = algorithms[index] == SCHEDULER_ALGORITHM_ROUND_ROBIN
            ? 4
            : 0;
        size_t process_index;
        if (scheduler_run_workload(snapshot, 3, algorithms[index], quantum,
                                   &compared[index]) != SCHEDULER_RESULT_OK) {
            return fail("run all algorithms on shared snapshot");
        }
        for (process_index = 0; process_index < 3; process_index++) {
            if (compared[index].processes[process_index].pid
                    != snapshot[process_index].pid
                || compared[index].processes[process_index]
                       .logical_arrival_time
                       != snapshot[process_index].logical_arrival_time
                || compared[index].processes[process_index]
                       .original_cpu_burst
                       != snapshot[process_index].cpu_burst_time) {
                return fail("comparison algorithms share the same snapshot");
            }
        }
    }
    if (scheduler_run_workload(snapshot, 3, SCHEDULER_ALGORITHM_FCFS, 0,
                               &repeated_fcfs) != SCHEDULER_RESULT_OK
        || !same_result(&original_fcfs, &repeated_fcfs)) {
        return fail("comparison algorithms do not affect later runs");
    }
    for (index = 0; index < 4; index++) {
        scheduler_result_clear(&compared[index]);
    }
    scheduler_result_clear(&original_fcfs);
    scheduler_result_clear(&repeated_fcfs);
    return 0;
}

int main(void)
{
    if (test_fcfs_and_metrics() != 0 || test_sjf_choice_and_ties() != 0
        || test_priority_ordering() != 0
        || test_round_robin_arrivals_queue_and_metrics() != 0
        || test_round_robin_idle_and_individual_segments() != 0
        || test_validation_determinism_and_result_storage() != 0
        || test_process_manager_snapshot_integrity() != 0
        || test_logical_arrivals_for_ready_snapshot() != 0
        || test_independent_comparison_workloads() != 0) {
        return 1;
    }
    puts("Scheduler tests passed.");
    return 0;
}
