#ifndef SHADOW_PROCESS_H
#define SHADOW_PROCESS_H

#include <stdint.h>
#include <time.h>

#include "config.h"

typedef uint32_t ProcessId;

typedef enum {
    PROCESS_STATE_NEW = 0,
    PROCESS_STATE_READY,
    PROCESS_STATE_RUNNING,
    PROCESS_STATE_WAITING,
    PROCESS_STATE_SUSPENDED,
    PROCESS_STATE_TERMINATED
} ProcessState;

typedef struct {
    ProcessId pid;
    char name[SHADOW_PROCESS_NAME_CAPACITY];
    ProcessState state;
    ProcessState suspended_from_state;
    uint32_t priority;
    uint32_t cpu_burst_time;
    uint32_t remaining_cpu_time;
    uint32_t memory_requirement_kb;
    uint64_t arrival_time_ms;
    time_t creation_timestamp;
    uint64_t execution_time_ms;
    uint64_t running_since_ms;
    int exit_code;
    time_t termination_timestamp;
    char termination_reason[SHADOW_PROCESS_EXIT_REASON_CAPACITY];
    int occupied;
} ProcessControlBlock;

const char *process_state_name(ProcessState state);
int process_state_transition_is_valid(ProcessState from, ProcessState to);

#endif
