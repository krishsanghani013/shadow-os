set(log_path "${SHADOW_OS_TEST_WORKING_DIRECTORY}/logs/shadow.log")
file(MAKE_DIRECTORY "${SHADOW_OS_TEST_WORKING_DIRECTORY}/logs")
file(MAKE_DIRECTORY "${SHADOW_OS_TEST_WORKING_DIRECTORY}/storage")
file(REMOVE "${SHADOW_OS_TEST_WORKING_DIRECTORY}/storage/shadow.vfs.a")
file(REMOVE "${SHADOW_OS_TEST_WORKING_DIRECTORY}/storage/shadow.vfs.b")
file(REMOVE "${SHADOW_OS_TEST_WORKING_DIRECTORY}/storage/shadow.vfs.tmp")
file(WRITE "${log_path}" "stale integration log marker\n")
file(REMOVE "${log_path}")

execute_process(
    COMMAND "${SHADOW_OS_EXECUTABLE}"
    INPUT_FILE "${CMAKE_CURRENT_LIST_DIR}/shell_integration_input.txt"
    OUTPUT_VARIABLE output
    ERROR_VARIABLE errors
    RESULT_VARIABLE result
    WORKING_DIRECTORY "${SHADOW_OS_TEST_WORKING_DIRECTORY}"
    TIMEOUT 10
)

if(NOT result EQUAL 0)
    message(FATAL_ERROR "SHADOW OS exited with '${result}'. stderr: ${errors}")
endif()

foreach(expected
        "SYSTEM INITIALIZATION COMPLETE"
        "Usage: echo <text>"
        "no help available for command 'missing'"
        "hello world"
        "not a Windows account"
        "Local system date and time:"
        "Simulator uptime:"
        "Command history:"
        "Command history cleared."
        "No commands in history."
        "Error: usage: version"
        "Error: unmatched double quote."
        "Error: unknown command 'missing-command'"
        "System restarted successfully."
        "SHADOW OS version 0.1.0"
        "SHADOW OS process management"
        "No process records."
        "Created process 'browser' with PID 1."
        "Created process 'browser' with PID 2."
        "SHADOW OS simulated virtual memory"
        "Virtual-memory commands:"
        "Virtual address space for PID 1:"
        "virtual address 4097 -> physical address 1"
        "Page table for PID 1"
        "Frame PID Page"
        "Virtual-memory statistics:"
        "FIFO isolated trace for PID 1:"
        "Optimal (trace only) isolated trace for PID 1:"
        "256 pages)"
        "Virtual address space for PID 1"
        "Address spaces: 0"
        "SHADOW OS simulated contiguous memory"
        "Simulated physical memory:"
        "SHADOW OS MEMORY MAP"
        "Memory allocation statistics:"
        "Allocated 256 KB to PID 1 at 0 KB."
        "No active memory allocations."
        "Allocated: 256 KB"
        "Memory allocation strategy set to Best Fit."
        "PID          NAME"
        "State: READY"
        "Process PID 1 suspended successfully."
        "Process PID 1 resumed successfully."
        "Process PID 1 terminated successfully."
        "Error: process is already terminated."
        "Termination reason: terminated by user"
        "Process table statistics:"
        "process ID was not found"
        "CPU burst is outside the supported range."
        "Process states and legal transitions:"
        "Scheduler commands:"
        "Logical scheduler time (ms); manager timestamps are not used"
        "Algorithm: FCFS"
        "Algorithm: SJF"
        "Algorithm: Priority"
        "Algorithm: Round Robin (quantum=4)"
        "Gantt chart (start | process | end):"
        "Algorithm comparison (same READY-process snapshot):"
        "Round Robin comparison quantum: 4"
        "Average waiting:"
        "CPU utilization:"
        "Throughput:"
        "no eligible READY processes."
        "SHADOW OS simulated virtual filesystem"
        "Virtual filesystem commands:"
        "Directory created."
        "Current directory changed."
        "/docs"
        "File created."
        "File written."
        "meeting notes"
        "File appended."
        "meeting notes updated"
        "Type: FILE"
        "VFS storage:"
        "/"
        "meeting notes updated again"
        "Current directory changed."
        "SHADOW OS is shutting down.")
    string(FIND "${output}" "${expected}" found)
    if(found EQUAL -1)
        message(FATAL_ERROR
            "Expected output '${expected}' was not found. Output:\n${output}\nErrors:\n${errors}")
    endif()
endforeach()

foreach(expected_error
        "usage: scheduler run rr <positive quantum>"
        "algorithm must be fcfs, sjf, priority, or rr"
        "process already has an active memory allocation"
        "process ID was not found"
        "memory size must be positive and within capacity"
        "process has no active memory allocation"
        "strategy must be first, best, or worst"
        "Optimal replacement requires a complete reference trace")
    string(FIND "${errors}" "${expected_error}" found)
    if(found EQUAL -1)
        message(FATAL_ERROR
            "Expected scheduler error '${expected_error}' was not found. Errors:\n${errors}")
    endif()
endforeach()

string(FIND "${errors}" "usage: history [clear]" history_error_found)
if(history_error_found EQUAL -1)
    message(FATAL_ERROR
        "Expected invalid history-subcommand error was not found. Errors:\n${errors}")
endif()
string(FIND "${errors}" "PID must be a positive 32-bit integer."
       invalid_pid_error_found)
if(invalid_pid_error_found EQUAL -1)
    message(FATAL_ERROR "Expected invalid PID diagnostic was not found.")
endif()

string(REPEAT "x" 256 overlong_command)
set(overlong_input "${SHADOW_OS_TEST_WORKING_DIRECTORY}/overlong-input.txt")
file(WRITE "${overlong_input}" "${overlong_command}\nshutdown\n")
execute_process(
    COMMAND "${SHADOW_OS_EXECUTABLE}"
    INPUT_FILE "${overlong_input}"
    OUTPUT_VARIABLE overlong_output
    ERROR_VARIABLE overlong_errors
    RESULT_VARIABLE overlong_result
    WORKING_DIRECTORY "${SHADOW_OS_TEST_WORKING_DIRECTORY}"
    TIMEOUT 10
)
if(NOT overlong_result EQUAL 0)
    message(FATAL_ERROR
        "SHADOW OS failed after an overlong input line: ${overlong_errors}")
endif()
string(FIND "${overlong_errors}" "command exceeds the maximum length"
       overlong_error_found)
if(overlong_error_found EQUAL -1)
    message(FATAL_ERROR "Overlong interactive input was not rejected.")
endif()
string(FIND "${overlong_output}" "SHADOW OS is shutting down."
       shutdown_found)
if(shutdown_found EQUAL -1)
    message(FATAL_ERROR "Shell did not continue after rejecting overlong input.")
endif()

file(READ "${log_path}" log_contents)
string(FIND "${log_contents}" "stale integration log marker" stale_log_found)
if(NOT stale_log_found EQUAL -1)
    message(FATAL_ERROR "Integration log was not cleared before the test run.")
endif()
foreach(expected_log
        "Shell started"
        "Shell command executed: echo"
        "Unknown shell command entered"
        "Invalid arguments for shell command"
        "Shell parser rejected input"
        "Command history cleared"
        "Process manager initialized"
        "Process created PID=1"
        "Process suspended PID=1"
        "Process resumed PID=1"
        "Process terminated PID=1"
        "Simulated memory allocated to process"
        "Process memory released on termination"
        "Scheduler simulation completed"
        "Scheduler comparison completed"
        "VFS directory created"
        "VFS file created"
        "VFS file written"
        "VFS file appended"
        "Shell shutdown requested")
    string(FIND "${log_contents}" "${expected_log}" found)
    if(found EQUAL -1)
        message(FATAL_ERROR "Expected log event '${expected_log}' was not found.")
    endif()
endforeach()

message(STATUS "Shell integration checks passed.")
