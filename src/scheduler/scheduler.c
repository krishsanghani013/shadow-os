#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "scheduler.h"

static int compare_process_arrival_pid(const void *left, const void *right)
{
    const ScheduledProcess *a = left;
    const ScheduledProcess *b = right;

    if (a->logical_arrival_time < b->logical_arrival_time) {
        return -1;
    }
    if (a->logical_arrival_time > b->logical_arrival_time) {
        return 1;
    }
    if (a->pid < b->pid) {
        return -1;
    }
    if (a->pid > b->pid) {
        return 1;
    }
    return 0;
}

static int valid_algorithm(SchedulerAlgorithm algorithm)
{
    return algorithm >= SCHEDULER_ALGORITHM_FCFS
        && algorithm <= SCHEDULER_ALGORITHM_ROUND_ROBIN;
}

const char *scheduler_algorithm_name(SchedulerAlgorithm algorithm)
{
    switch (algorithm) {
    case SCHEDULER_ALGORITHM_FCFS:
        return "FCFS";
    case SCHEDULER_ALGORITHM_SJF:
        return "SJF";
    case SCHEDULER_ALGORITHM_PRIORITY:
        return "Priority";
    case SCHEDULER_ALGORITHM_ROUND_ROBIN:
        return "Round Robin";
    default:
        return "Unknown";
    }
}

const char *scheduler_status_name(SchedulerStatus status)
{
    switch (status) {
    case SCHEDULER_RESULT_OK:
        return "success";
    case SCHEDULER_RESULT_INVALID_ARGUMENT:
        return "invalid scheduler argument";
    case SCHEDULER_RESULT_NO_ELIGIBLE_PROCESSES:
        return "no eligible READY processes";
    case SCHEDULER_RESULT_INVALID_QUANTUM:
        return "Round Robin quantum must be positive";
    case SCHEDULER_RESULT_INVALID_WORKLOAD:
        return "invalid scheduling workload";
    case SCHEDULER_RESULT_ALLOCATION_FAILED:
        return "scheduler memory allocation failed";
    case SCHEDULER_RESULT_TIME_OVERFLOW:
        return "simulated time overflow";
    default:
        return "unknown scheduler error";
    }
}

void scheduler_result_clear(SchedulerResult *result)
{
    if (result != NULL) {
        free(result->processes);
        free(result->segments);
        memset(result, 0, sizeof(*result));
    }
}

void scheduler_initialize(Scheduler *scheduler)
{
    if (scheduler != NULL) {
        memset(scheduler, 0, sizeof(*scheduler));
    }
}

void scheduler_destroy(Scheduler *scheduler)
{
    if (scheduler != NULL) {
        scheduler_result_clear(&scheduler->last_result);
        scheduler->has_result = 0;
    }
}

static int input_workload_is_valid(const SchedulerInputProcess *workload,
                                   size_t process_count)
{
    size_t index;

    if (workload == NULL || process_count == 0
        || process_count > SHADOW_PROCESS_CAPACITY) {
        return 0;
    }
    for (index = 0; index < process_count; index++) {
        size_t other;
        if (workload[index].pid == 0 || workload[index].cpu_burst_time == 0
            || memchr(workload[index].name, '\0',
                      sizeof(workload[index].name)) == NULL
            || workload[index].name[0] == '\0') {
            return 0;
        }
        for (other = 0; other < index; other++) {
            if (workload[other].pid == workload[index].pid) {
                return 0;
            }
        }
    }
    return 1;
}

static SchedulerStatus append_segment(SchedulerResult *result, ProcessId pid,
                                      uint64_t start_time,
                                      uint64_t end_time, int is_idle,
                                      size_t *capacity)
{
    SchedulerSegment *segments;
    size_t new_capacity;

    if (end_time <= start_time) {
        return SCHEDULER_RESULT_INVALID_WORKLOAD;
    }
    if (result->segment_count == *capacity) {
        if (*capacity == 0) {
            new_capacity = 16;
        } else if (*capacity > SIZE_MAX / 2) {
            return SCHEDULER_RESULT_ALLOCATION_FAILED;
        } else {
            new_capacity = *capacity * 2;
        }
        if (new_capacity > SIZE_MAX / sizeof(*segments)) {
            return SCHEDULER_RESULT_ALLOCATION_FAILED;
        }
        segments = realloc(result->segments,
                           new_capacity * sizeof(*segments));
        if (segments == NULL) {
            return SCHEDULER_RESULT_ALLOCATION_FAILED;
        }
        result->segments = segments;
        *capacity = new_capacity;
    }

    result->segments[result->segment_count].pid = pid;
    result->segments[result->segment_count].start_time = start_time;
    result->segments[result->segment_count].end_time = end_time;
    result->segments[result->segment_count].is_idle = is_idle;
    result->segment_count++;
    return SCHEDULER_RESULT_OK;
}

static size_t first_unfinished_arrival(const SchedulerResult *result,
                                       uint64_t now)
{
    size_t index;
    size_t selected = result->process_count;

    for (index = 0; index < result->process_count; index++) {
        const ScheduledProcess *process = &result->processes[index];
        if (process->remaining_cpu_burst > 0
            && process->logical_arrival_time > now
            && (selected == result->process_count
                || process->logical_arrival_time
                       < result->processes[selected].logical_arrival_time
                || (process->logical_arrival_time
                        == result->processes[selected].logical_arrival_time
                    && process->pid < result->processes[selected].pid))) {
            selected = index;
        }
    }
    return selected;
}

static size_t select_nonpreemptive(const SchedulerResult *result,
                                   SchedulerAlgorithm algorithm,
                                   uint64_t now)
{
    size_t index;
    size_t selected = result->process_count;

    for (index = 0; index < result->process_count; index++) {
        const ScheduledProcess *candidate = &result->processes[index];
        const ScheduledProcess *current;

        if (candidate->remaining_cpu_burst == 0
            || candidate->logical_arrival_time > now) {
            continue;
        }
        if (selected == result->process_count) {
            selected = index;
            continue;
        }
        current = &result->processes[selected];
        if (algorithm == SCHEDULER_ALGORITHM_FCFS) {
            if (candidate->logical_arrival_time
                    < current->logical_arrival_time
                || (candidate->logical_arrival_time
                        == current->logical_arrival_time
                    && candidate->pid < current->pid)) {
                selected = index;
            }
        } else if (algorithm == SCHEDULER_ALGORITHM_SJF) {
            if (candidate->original_cpu_burst < current->original_cpu_burst
                || (candidate->original_cpu_burst
                        == current->original_cpu_burst
                    && (candidate->logical_arrival_time
                            < current->logical_arrival_time
                        || (candidate->logical_arrival_time
                                == current->logical_arrival_time
                            && candidate->pid < current->pid)))) {
                selected = index;
            }
        } else if (candidate->priority < current->priority
                   || (candidate->priority == current->priority
                       && (candidate->logical_arrival_time
                               < current->logical_arrival_time
                           || (candidate->logical_arrival_time
                                   == current->logical_arrival_time
                               && candidate->pid < current->pid)))) {
            selected = index;
        }
    }
    return selected;
}

static SchedulerStatus execute_nonpreemptive(SchedulerResult *result,
                                             size_t *segment_capacity)
{
    uint64_t now = 0;
    size_t completed = 0;

    while (completed < result->process_count) {
        size_t selected = select_nonpreemptive(result, result->algorithm, now);
        ScheduledProcess *process;
        uint64_t start_time;
        uint64_t end_time;
        SchedulerStatus status;

        if (selected == result->process_count) {
            size_t next = first_unfinished_arrival(result, now);
            if (next == result->process_count) {
                return SCHEDULER_RESULT_INVALID_WORKLOAD;
            }
            status = append_segment(result, 0, now,
                                    result->processes[next]
                                        .logical_arrival_time, 1,
                                    segment_capacity);
            if (status != SCHEDULER_RESULT_OK) {
                return status;
            }
            now = result->processes[next].logical_arrival_time;
            continue;
        }

        process = &result->processes[selected];
        start_time = now;
        if (!process->has_started) {
            process->has_started = 1;
            process->first_start_time = now;
        }
        if (UINT64_MAX - now < process->remaining_cpu_burst) {
            return SCHEDULER_RESULT_TIME_OVERFLOW;
        }
        end_time = now + process->remaining_cpu_burst;
        status = append_segment(result, process->pid, start_time, end_time, 0,
                                segment_capacity);
        if (status != SCHEDULER_RESULT_OK) {
            return status;
        }
        process->remaining_cpu_burst = 0;
        process->completion_time = end_time;
        now = end_time;
        completed++;
    }
    return SCHEDULER_RESULT_OK;
}

static void queue_push(size_t *queue, size_t capacity, size_t *tail,
                       size_t *count, size_t process_index)
{
    queue[*tail] = process_index;
    *tail = (*tail + 1) % capacity;
    (*count)++;
}

static size_t queue_pop(const size_t *queue, size_t capacity, size_t *head,
                        size_t *count)
{
    size_t process_index = queue[*head];
    *head = (*head + 1) % capacity;
    (*count)--;
    return process_index;
}

static void enqueue_arrivals(SchedulerResult *result, uint64_t now,
                             unsigned char *arrived, size_t *queue,
                             size_t *tail, size_t *queue_count)
{
    size_t index;

    for (index = 0; index < result->process_count; index++) {
        if (!arrived[index]
            && result->processes[index].logical_arrival_time <= now) {
            arrived[index] = 1;
            queue_push(queue, result->process_count, tail, queue_count, index);
        }
    }
}

static SchedulerStatus execute_round_robin(SchedulerResult *result,
                                           size_t *segment_capacity)
{
    size_t *queue = NULL;
    unsigned char *arrived = NULL;
    size_t head = 0;
    size_t tail = 0;
    size_t queue_count = 0;
    size_t completed = 0;
    uint64_t now = 0;
    SchedulerStatus status = SCHEDULER_RESULT_OK;

    queue = malloc(result->process_count * sizeof(*queue));
    arrived = calloc(result->process_count, sizeof(*arrived));
    if (queue == NULL || arrived == NULL) {
        free(queue);
        free(arrived);
        return SCHEDULER_RESULT_ALLOCATION_FAILED;
    }

    while (completed < result->process_count) {
        size_t selected;
        ScheduledProcess *process;
        uint32_t slice;
        uint64_t end_time;

        enqueue_arrivals(result, now, arrived, queue, &tail, &queue_count);
        if (queue_count == 0) {
            size_t next = first_unfinished_arrival(result, now);
            if (next == result->process_count) {
                status = SCHEDULER_RESULT_INVALID_WORKLOAD;
                break;
            }
            status = append_segment(result, 0, now,
                                    result->processes[next]
                                        .logical_arrival_time, 1,
                                    segment_capacity);
            if (status != SCHEDULER_RESULT_OK) {
                break;
            }
            now = result->processes[next].logical_arrival_time;
            enqueue_arrivals(result, now, arrived, queue, &tail,
                             &queue_count);
        }

        selected = queue_pop(queue, result->process_count, &head,
                             &queue_count);
        process = &result->processes[selected];
        if (!process->has_started) {
            process->has_started = 1;
            process->first_start_time = now;
        }
        slice = process->remaining_cpu_burst < result->quantum
            ? process->remaining_cpu_burst
            : result->quantum;
        if (UINT64_MAX - now < slice) {
            status = SCHEDULER_RESULT_TIME_OVERFLOW;
            break;
        }
        end_time = now + slice;
        status = append_segment(result, process->pid, now, end_time, 0,
                                segment_capacity);
        if (status != SCHEDULER_RESULT_OK) {
            break;
        }
        now = end_time;
        process->remaining_cpu_burst -= slice;

        /* Enqueue arrivals due within the slice before requeueing this process. */
        enqueue_arrivals(result, now, arrived, queue, &tail, &queue_count);
        if (process->remaining_cpu_burst == 0) {
            process->completion_time = now;
            completed++;
        } else {
            queue_push(queue, result->process_count, &tail, &queue_count,
                       selected);
        }
    }

    free(queue);
    free(arrived);
    return status;
}

static SchedulerStatus calculate_metrics(SchedulerResult *result)
{
    uint64_t completion = 0;
    uint64_t busy = 0;
    double waiting_sum = 0.0;
    double turnaround_sum = 0.0;
    double response_sum = 0.0;
    size_t index;

    for (index = 0; index < result->process_count; index++) {
        ScheduledProcess *process = &result->processes[index];

        if (!process->has_started
            || process->completion_time < process->logical_arrival_time) {
            return SCHEDULER_RESULT_INVALID_WORKLOAD;
        }
        process->turnaround_time =
            process->completion_time - process->logical_arrival_time;
        if (process->turnaround_time < process->original_cpu_burst) {
            return SCHEDULER_RESULT_INVALID_WORKLOAD;
        }
        process->waiting_time =
            process->turnaround_time - process->original_cpu_burst;
        process->response_time =
            process->first_start_time - process->logical_arrival_time;
        waiting_sum += (double)process->waiting_time;
        turnaround_sum += (double)process->turnaround_time;
        response_sum += (double)process->response_time;
        if (process->completion_time > completion) {
            completion = process->completion_time;
        }
        busy += process->original_cpu_burst;
    }

    result->cpu_busy_time = busy;
    result->total_elapsed_time = completion;
    result->cpu_idle_time = completion - busy;
    result->average_waiting_time =
        waiting_sum / (double)result->process_count;
    result->average_turnaround_time =
        turnaround_sum / (double)result->process_count;
    result->average_response_time =
        response_sum / (double)result->process_count;
    if (completion > 0) {
        result->cpu_utilization_percent =
            (double)busy * 100.0 / (double)completion;
        result->throughput =
            (double)result->process_count / (double)completion;
    }
    return SCHEDULER_RESULT_OK;
}

SchedulerStatus scheduler_run_workload(
    const SchedulerInputProcess *workload,
    size_t process_count,
    SchedulerAlgorithm algorithm,
    uint32_t quantum,
    SchedulerResult *result)
{
    SchedulerResult working = {0};
    SchedulerStatus status;
    size_t segment_capacity = 0;
    size_t index;

    if (result == NULL) {
        return SCHEDULER_RESULT_INVALID_ARGUMENT;
    }
    if (!valid_algorithm(algorithm)) {
        return SCHEDULER_RESULT_INVALID_ARGUMENT;
    }
    if (algorithm == SCHEDULER_ALGORITHM_ROUND_ROBIN && quantum == 0) {
        return SCHEDULER_RESULT_INVALID_QUANTUM;
    }
    if (!input_workload_is_valid(workload, process_count)) {
        return process_count == 0
            ? SCHEDULER_RESULT_NO_ELIGIBLE_PROCESSES
            : SCHEDULER_RESULT_INVALID_WORKLOAD;
    }

    working.processes = calloc(process_count, sizeof(*working.processes));
    if (working.processes == NULL) {
        return SCHEDULER_RESULT_ALLOCATION_FAILED;
    }
    working.algorithm = algorithm;
    working.quantum = algorithm == SCHEDULER_ALGORITHM_ROUND_ROBIN
        ? quantum
        : 0;
    working.process_count = process_count;
    for (index = 0; index < process_count; index++) {
        ScheduledProcess *process = &working.processes[index];
        process->pid = workload[index].pid;
        memcpy(process->name, workload[index].name, sizeof(process->name));
        process->logical_arrival_time =
            workload[index].logical_arrival_time;
        process->original_cpu_burst = workload[index].cpu_burst_time;
        process->remaining_cpu_burst = workload[index].cpu_burst_time;
        process->priority = workload[index].priority;
    }
    qsort(working.processes, process_count, sizeof(*working.processes),
          compare_process_arrival_pid);

    if (algorithm == SCHEDULER_ALGORITHM_ROUND_ROBIN) {
        status = execute_round_robin(&working, &segment_capacity);
    } else {
        status = execute_nonpreemptive(&working, &segment_capacity);
    }
    if (status == SCHEDULER_RESULT_OK) {
        status = calculate_metrics(&working);
    }
    if (status != SCHEDULER_RESULT_OK) {
        scheduler_result_clear(&working);
        return status;
    }

    scheduler_result_clear(result);
    *result = working;
    return SCHEDULER_RESULT_OK;
}

SchedulerStatus scheduler_snapshot_ready(const ProcessManager *manager,
                                         SchedulerInputProcess *buffer,
                                         size_t capacity,
                                         size_t *process_count)
{
    ProcessStatistics statistics;
    size_t count = 0;
    size_t index;

    if (manager == NULL || buffer == NULL || process_count == NULL) {
        return SCHEDULER_RESULT_INVALID_ARGUMENT;
    }
    process_manager_get_statistics(manager, &statistics);
    for (index = 0; index < statistics.total_records; index++) {
        const ProcessControlBlock *process =
            process_manager_record_at(manager, index);

        if (process != NULL && process->state == PROCESS_STATE_READY) {
            if (count == capacity) {
                return SCHEDULER_RESULT_INVALID_WORKLOAD;
            }
            buffer[count].pid = process->pid;
            memcpy(buffer[count].name, process->name,
                   sizeof(buffer[count].name));
            buffer[count].logical_arrival_time = 0;
            buffer[count].cpu_burst_time = process->cpu_burst_time;
            buffer[count].priority = process->priority;
            count++;
        }
    }
    if (count == 0) {
        *process_count = 0;
        return SCHEDULER_RESULT_NO_ELIGIBLE_PROCESSES;
    }
    *process_count = count;
    return SCHEDULER_RESULT_OK;
}

SchedulerStatus scheduler_run(const ProcessManager *manager,
                              SchedulerAlgorithm algorithm,
                              uint32_t quantum,
                              SchedulerResult *result)
{
    SchedulerInputProcess workload[SHADOW_PROCESS_CAPACITY];
    size_t count = 0;
    SchedulerStatus status;

    if (manager == NULL || result == NULL) {
        return SCHEDULER_RESULT_INVALID_ARGUMENT;
    }
    if (!valid_algorithm(algorithm)) {
        return SCHEDULER_RESULT_INVALID_ARGUMENT;
    }
    if (algorithm == SCHEDULER_ALGORITHM_ROUND_ROBIN && quantum == 0) {
        return SCHEDULER_RESULT_INVALID_QUANTUM;
    }
    status = scheduler_snapshot_ready(manager, workload,
                                      SHADOW_PROCESS_CAPACITY, &count);
    if (status != SCHEDULER_RESULT_OK) {
        return status;
    }
    return scheduler_run_workload(workload, count, algorithm, quantum, result);
}

SchedulerStatus scheduler_run_and_store(Scheduler *scheduler,
                                        const ProcessManager *manager,
                                        SchedulerAlgorithm algorithm,
                                        uint32_t quantum)
{
    SchedulerResult result = {0};
    SchedulerStatus status;

    if (scheduler == NULL) {
        return SCHEDULER_RESULT_INVALID_ARGUMENT;
    }
    status = scheduler_run(manager, algorithm, quantum, &result);
    if (status != SCHEDULER_RESULT_OK) {
        return status;
    }
    scheduler_result_clear(&scheduler->last_result);
    scheduler->last_result = result;
    scheduler->has_result = 1;
    return SCHEDULER_RESULT_OK;
}

void scheduler_print_result(const SchedulerResult *result, FILE *output)
{
    size_t index;

    if (result == NULL || output == NULL || result->process_count == 0) {
        return;
    }
    (void)fprintf(output,
                  "Logical scheduler time (ms); manager timestamps are not used\n");
    (void)fprintf(output, "Algorithm: %s",
                  scheduler_algorithm_name(result->algorithm));
    if (result->algorithm == SCHEDULER_ALGORITHM_ROUND_ROBIN) {
        (void)fprintf(output, " (quantum=%" PRIu32 ")", result->quantum);
    }
    (void)fprintf(output, "\nGantt chart (start | process | end):\n");
    for (index = 0; index < result->segment_count; index++) {
        const SchedulerSegment *segment = &result->segments[index];
        if (segment->is_idle) {
            (void)fprintf(output, "  %" PRIu64 " | IDLE | %" PRIu64 "\n",
                          segment->start_time, segment->end_time);
        } else {
            (void)fprintf(output, "  %" PRIu64 " | PID %" PRIu32
                          " | %" PRIu64 "\n",
                          segment->start_time, segment->pid,
                          segment->end_time);
        }
    }
    (void)fprintf(output, "Per-process metrics:\n");
    for (index = 0; index < result->process_count; index++) {
        const ScheduledProcess *process = &result->processes[index];
        (void)fprintf(output,
                      "  PID %" PRIu32 " %-16s logical_arrival=%" PRIu64
                      " burst=%" PRIu32 " first=%" PRIu64
                      " completion=%" PRIu64 " waiting=%" PRIu64
                      " turnaround=%" PRIu64 " response=%" PRIu64 "\n",
                      process->pid, process->name,
                      process->logical_arrival_time,
                      process->original_cpu_burst, process->first_start_time,
                      process->completion_time, process->waiting_time,
                      process->turnaround_time, process->response_time);
    }
    (void)fprintf(output,
                  "Average waiting: %.2f\n"
                  "Average turnaround: %.2f\n"
                  "Average response: %.2f\n"
                  "Total elapsed: %" PRIu64 "\n"
                  "CPU busy: %" PRIu64 "\n"
                  "CPU idle: %" PRIu64 "\n"
                  "CPU utilization: %.2f%%\n"
                  "Throughput: %.6f processes/ms\n",
                  result->average_waiting_time,
                  result->average_turnaround_time,
                  result->average_response_time,
                  result->total_elapsed_time, result->cpu_busy_time,
                  result->cpu_idle_time, result->cpu_utilization_percent,
                  result->throughput);
}
