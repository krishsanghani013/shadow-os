# SHADOW OS

SHADOW OS is a Windows-hosted operating system simulator written in C11. It is
a normal application: it does not boot on bare metal, control hardware, or
report live Windows hardware metrics.

## Implemented phases

- [x] C11/CMake foundation and warning-enabled GCC build
- [x] Simulated kernel startup, state, uptime, shutdown, and restart
- [x] Terminal boot sequence and command prompt
- [x] Modular command registry, lookup, dispatch, and argument validation
- [x] Bounded command registration API for subsystem command modules
- [x] Bounded quoted-argument parser with explicit result codes
- [x] Bounded command history with outer-whitespace-normalized duplicate
      suppression and clear support
- [x] `help [command]`, `echo`, `whoami`, `date`, `uptime`, and `history`
- [x] Shell activity logging without logging command arguments
- [x] Parser, history, and end-to-end shell tests registered with CTest
- [x] Bounded simulated process table with monotonic PIDs and lifecycle APIs
- [x] Validated process states, suspension/resumption, termination, statistics,
      and slot reclamation
- [x] Registered `process` command module and process-manager tests
- [x] Discrete-event CPU scheduling simulations and scheduler tests
- [x] Simulated contiguous memory manager and memory tests
- [x] Coordinated process termination and allocation cleanup
- [ ] Filesystem, synchronization, monitoring, and graphical
      subsystems (later phases)

## Requirements

- CMake 3.16 or newer
- GCC/MinGW-w64 (MSYS2 UCRT64 is the intended Windows toolchain)

## Build and test

From the project root in a MinGW-w64 terminal or PowerShell with CMake installed:

```powershell
cmake -S . -B build -G "MinGW Makefiles"
cmake --build build
ctest --test-dir build --output-on-failure
```

The target also enables `-Wall -Wextra -Wpedantic` with GCC. The shell log is
appended to `logs/shadow.log`; run the application from the project root so
the relative log path resolves. The integration test removes its previous log
before launching the simulator.

## Run

```powershell
.\build\shadow_os.exe
```

Commands: `help [command]`, `clear`, `version`, `sysinfo`, `shutdown`,
`restart`, `echo <text>`, `whoami`, `date`, `uptime`, and `history [clear]`.
Process commands: `process`, `process list`, `process create <name> <priority>
<burst> <memory_kb>`, `process inspect <pid>`, `process terminate <pid>`,
`process suspend <pid>`, `process resume <pid>`, `process stats`, and
`process states`. Scheduler commands: `scheduler help`, `scheduler run fcfs`,
`scheduler run sjf`, `scheduler run priority`, `scheduler run rr <quantum>`,
`scheduler compare`, and `scheduler result`. Memory commands: `memory`,
`memory help`, `memory info`, `memory map`, `memory stats`,
`memory allocate <pid> <size_kb>`, `memory free <pid>`,
`memory strategy <first|best|worst>`, and `memory allocations`.
Double quotes group text into one argument, for example `echo "hello world"`.
History is held in memory for the current shell session (up to 32 entries),
skips the history command itself, ignores leading/trailing whitespace when
checking consecutive duplicates while preserving the original entry, and does
not provide arrow-key navigation.
The parser accepts commands up to 255 bytes and at most 16 total arguments.
On startup, the simulator prints its initialization sequence and enters the
`root@shadow:~$` prompt. `clear` uses the Windows console API when attached to
a console and a safe spacing fallback otherwise. `whoami` displays a simulated
identity, not the current Windows account. `sysinfo` labels simulator metrics
as simulated.

## Process manager

The process manager owns a fixed table of 64 simulated processes. PID 0 is
reserved; PIDs start at 1, increase monotonically, and are never reused in the
same manager session. Allocation fails safely after the 32-bit PID range is
exhausted. Names may be duplicated; PID is the unique identity, and name
lookup returns the active process with the lowest PID.

Supported creation values are names up to 31 ASCII letters/digits/underscores/
hyphens (starting with a letter or underscore), priorities 0-31, CPU bursts
1-1,000,000 simulated milliseconds, and memory requests 1-1,048,576 KB.
Creation puts the process in READY. This phase does not schedule or execute CPU
work, so remaining CPU time is unchanged; accumulated running time measures
elapsed host milliseconds while a process is explicitly marked RUNNING.

Terminated records remain inspectable until the table needs room. Creation
uses an empty slot first, then reclaims the first terminated record that has no
associated memory allocation. A reclaimed record can no longer be inspected,
but its PID is still never reused. Suspending a READY or WAITING process saves
its prior state; resume restores that state. The process manager is initialized
and shut down with the simulated kernel, so restart resets the process table
and PID sequence.

The kernel binds a process-lifecycle coordinator to the process and memory
managers. Both `process_manager_terminate()` and a transition to TERMINATED
release an associated allocation before committing process termination. A
failed cleanup leaves the process active, and terminated records with remaining
allocations are not reclaimable. The shell termination command uses the same
coordinator.

## CPU scheduling simulator

The scheduling engine runs a deterministic, discrete-event simulation over a
snapshot of processes currently in READY state. SUSPENDED, WAITING, RUNNING,
and TERMINATED processes are excluded. Simulations modify only their private
snapshot; they do not execute processes or change live process-manager records.

Supported algorithms:

- FCFS: non-preemptive, ordered by arrival time and then PID.
- SJF: non-preemptive; chooses the shortest original burst among arrived
  processes, then arrival time and PID.
- Priority: non-preemptive; a lower numeric priority means a higher priority,
  with arrival time and PID as tie-breakers.
- Round Robin: preemptive FIFO queue using `scheduler run rr <quantum>`, where
  quantum must be a positive integer. Processes arriving during a time slice
  enter the queue in arrival-time/PID order before the running process is
  requeued. `scheduler compare` uses a fixed RR quantum of 4.

The scheduler's logical time is measured in simulated milliseconds and is
separate from manager timestamps. When a READY-process snapshot is taken,
every included process gets logical arrival time 0, regardless of its stored
creation/arrival timestamp, so those processes are treated as simultaneous.
The process manager's original `arrival_time_ms` remains unchanged and is
available through process inspection. The scheduler never uses that host
elapsed-time value in its calculations. CPU bursts, Round Robin quantum, and
logical arrivals supplied to `scheduler_run_workload` all use simulated
milliseconds. Direct workloads can specify future logical arrivals to model
idle periods; manager snapshots start together and have no artificial initial
idle period.

Each result includes a Gantt timeline with explicit start/end times for every
execution and idle segment. RR slices remain separate segments. Per-process
turnaround is completion minus logical arrival, waiting is turnaround minus
original burst, and response is first start minus logical arrival. Aggregate
output includes the averages of these metrics, total elapsed from logical time
zero, CPU busy/idle time, utilization (busy / elapsed), and throughput
(completed processes / elapsed, per simulated millisecond).

These simulated milliseconds do not represent actual CPU speed or host
execution durations. The simulator does not execute Windows CPU work or create
operating-system processes or threads; scheduling results are illustrative
discrete-event simulations only.

## Simulated memory manager

The memory subsystem models **1,048,576 KB** of contiguous physical memory
using logical KB offsets. It does not allocate or control actual host RAM.
Allocations are fixed-table records keyed by process PID; they store a start
offset and exact requested size, so there is no internal fragmentation.

The runtime-selectable strategies are First Fit (first address-ordered region
that fits), Best Fit (smallest sufficient region), and Worst Fit (largest
sufficient region). Equal-sized candidates use the lower-address region.
Deallocation returns the region and merges adjacent free blocks. The free list
stays address-ordered; the map reports half-open address ranges `[start,end)`.

`memory info`, `memory map`, `memory stats`, and `memory allocations` inspect
the current layout. Use `memory allocate <pid> <size_kb>` and `memory free
<pid>` to change it, or `memory strategy <first|best|worst>` to select a
placement algorithm. External fragmentation is
`(1 - largest_free_block / total_free_memory) * 100`; it is zero when no free
memory remains. Statistics are calculated from allocation/free-block records.

Allocation requires an existing, non-terminated process and does not infer an
allocation from the PCB's `memory_kb` request. Coordinated process termination
releases its allocation; suspend and resume preserve it. The memory manager
remains independent of shell commands.

## Architecture

- `include/`: configuration and public kernel, logger, parser, history,
  command, shell, process-manager, process-lifecycle, scheduler, and
  memory-manager interfaces
- `src/kernel/`: startup sequencing, lifecycle, state, and simulated uptime
- `src/logger/`: timestamped append-only event logging
- `src/process/`: process table, lifecycle/state logic, process/memory
  coordinator, and shell command adapter; the manager itself has no shell
  dependency
- `src/scheduler/`: discrete-event algorithms, private simulation snapshots,
  metrics, Gantt segments, and shell command adapter
- `src/memory/`: contiguous simulated-memory allocation, statistics, and shell
  command adapter
- `src/shell/`: interactive loop, parser, bounded history, command registry,
  handlers, and argument validation
- `tests/`: parser, history, command-registry, process-manager, process
  lifecycle, scheduler, memory-manager, and shell integration tests
- `assets/`, `storage/`, `logs/`: resource and runtime-data locations

Virtual memory, filesystem, synchronization, monitoring, and graphics features
remain for later phases.

Subsystem command modules can provide a `ShellCommandRegistrationHook` to
`shell_run_with_registration`; the hook registers module definitions through
`shell_command_register` after built-ins are loaded. Registration validates
names, metadata, argument limits, duplicates, and handlers, and copies each
definition into a bounded registry without heap allocation.
