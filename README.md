# memory-aware-cpu-scheduler

A C++ operating systems simulator integrating CPU scheduling, virtual memory management, TLB simulation and thrashing control.

## Overview

Traditional textbook scheduling algorithms such as FCFS and Round Robin do not explicitly consider the proportion of a process's pages resident in RAM when selecting the next process. This project evaluates a memory-aware scheduling heuristic that uses page residency and ready-queue waiting time to improve performance under memory pressure.

This is a user-space simulator, not a real operating system or kernel modification.

## Features

- FCFS, Round Robin and memory-aware CPU scheduling.
- Process control blocks and six process states: New, Ready, Running, Blocked, Suspended and Done.
- Demand paging, per-process page tables and shared physical frames.
- FIFO, LRU and Optimal-inspired page replacement.
- PID-tagged TLB with LRU replacement and invalidation on page eviction.
- Configurable context switching overhead and page loading delay.
- Thrashing detection, process suspension and resumption.
- Detailed execution traces and comparative performance statistics.

## Requirements

- A C++17-compatible compiler (GCC/g++ or Clang).
- A terminal or an IDE such as VS Code.
- No external libraries required.

## Compilation and execution

Open a terminal in the folder containing `memory_scheduler_final.cpp`.

### Windows (PowerShell)

```powershell
g++ -std=c++17 memory_scheduler_final.cpp -o scheduler.exe
.\scheduler.exe
```

### Linux / macOS

```bash
g++ -std=c++17 memory_scheduler_final.cpp -o scheduler
./scheduler
```

If `g++` is not recognized, install a C++ compiler and add it to your PATH. On Windows, MSYS2 UCRT64 is one option.

## Menu options

| Option | Description |
| --- | --- |
| 1 | Enter a custom workload |
| 2 | Configure frames, quantum and page fault latency |
| 3 | Run FCFS with execution trace |
| 4 | Run Round Robin with execution trace |
| 5 | Run memory-aware scheduling with execution trace |
| 6 | Compare all three CPU schedulers |
| 7 | Exit |
| 8 | Configure replacement policy, TLB size and switch cost |
| 9 | Compare all nine scheduling/replacement combinations |
| 10 | Configure thrashing control |
| 11 | Compare thrashing control OFF versus ON |

## Default workload

| Process | Arrival | Virtual pages | CPU burst | Reference string |
| --- | ---: | ---: | ---: | --- |
| P1 | 0 | 3 | 8 | 0 1 0 2 0 1 0 2 |
| P2 | 0 | 3 | 6 | 0 1 2 0 1 2 |
| P3 | 2 | 2 | 6 | 0 1 0 1 0 1 |

Each successful memory reference consumes one unit of useful CPU time. The CPU burst input is the number of references, not the elapsed execution time including blocking and waiting.

| Setting | Default |
| --- | --- |
| Physical frames | 4 |
| Time quantum | 2 |
| Page fault latency | 3 |
| Replacement policy | LRU |
| TLB capacity | 2 |
| Context switch cost | 1 |
| Thrashing control | OFF |
| Fault threshold | 60% |
| Detection window | 12 |

## Custom input

Select option 1, then enter the number of processes. For each process, enter its arrival time, virtual page count and CPU burst, followed by exactly that many page references. Page numbers start at zero and must be smaller than the virtual page count.

Example input (including menu choice):

```text
1
3
0 3 8
0 1 0 2 0 1 0 2
0 3 6
0 1 2 0 1 2
2 2 6
0 1 0 1 0 1
```

Option 2 accepts `frames quantum latency`, e.g. `4 2 3`.

Option 8 accepts `replacement TLB_size switch_cost`, e.g. `1 2 1`. Replacement codes: 0 = FIFO, 1 = LRU, 2 = Optimal-inspired. A TLB size of zero disables caching.

Option 10 accepts `enabled threshold window`, e.g. `1 60 4`.

## Proposed scheduling algorithm

For each ready process, calculate:

```text
Score = 10 × (resident pages / total virtual pages) + (current time - readySince)
```

The process with the highest score is preferred. The residency ratio estimates memory readiness, while the waiting term provides aging to reduce starvation risk. The memory-aware policy uses a time quantum, like Round Robin. If all frames are pinned, a ready process that can retry a pinned page is prioritized to ensure progress.

The weight 10 is a heuristic design choice. The scheduler does not use future reference strings to calculate its score. However, the simulator uses reference strings to generate accesses, and the pinned-frame progress rule checks the pending reference.

## Memory management and thrashing control

A missing page causes a page fault. The simulator allocates a free frame or replaces an unpinned page, blocks the process for the configured latency, and allows it to retry later. Newly loaded frames remain pinned until their first successful access.

Thrashing control monitors a recent reference window (a fault and its successful retry are not counted twice). When the window is full, the fault rate meets the threshold, RAM is full and active virtual-page demand exceeds capacity, the controller may suspend an eligible ready process with the most resident frames. Processes owning pinned frames are excluded. Only one process is suspended at a time.

Suspension releases its frames and invalidates page-table and TLB mappings. The process resumes after the cooldown when sufficient frames are free, or when no other active process remains.

## Example results

The following results were reproduced by compiling and running the final source code with the default workload.

### Page faults with thrashing control disabled (option 9)

| Replacement | FCFS | Round Robin | Memory-aware |
| --- | ---: | ---: | ---: |
| FIFO | 20 | 20 | 18 |
| LRU | 20 | 20 | 19 |
| Optimal-inspired | 13 | 16 | 14 |

### Thrashing control comparison (options 10 and 11)

LRU, four frames, quantum 2, latency 3, threshold 60%, window 4:

| Metric | Memory-aware OFF | Memory-aware ON |
| --- | ---: | ---: |
| Page faults | 19 | 12 |
| Useful CPU utilization | 32.79% | 39.22% |
| Elapsed time | 61 | 51 |
| Context switches | 22 | 11 |
| Average waiting time | 31.67 | 12.00 |
| Average turnaround time | 57.33 | 38.00 |
| Estimated EAT (ns) | 210 | 190 |
| Total suspended time | 0 | 22 |

Page faults decreased by approximately 36.84% in this experiment. These results are workload-specific; the proposed scheduler does not always outperform traditional policies.

## Performance metrics

The simulator reports page faults, faults per completed reference, average waiting/turnaround/response times, useful CPU utilization, context switches, elapsed time, throughput, TLB hits and misses, switching overhead, estimated effective access time (EAT), suspension count and suspended time.

- Turnaround = completion time - arrival time.
- Response = first dispatch time - arrival time.
- Useful CPU utilization = useful execution time / elapsed time × 100.
- Throughput = completed processes / elapsed time.
- EAT models successful memory accesses separately from the scheduling clock; it excludes page fault service time. The reported TLB miss count includes fault attempts.

## Quick demonstration

Start with a fresh run and enter the following inputs in order:

```text
9
10
1 60 4
11
5
7
```

This compares nine combinations, enables thrashing control, compares control OFF and ON, displays a detailed memory-aware execution trace and exits.

## Limitations and future work

- Single simulated CPU and predefined memory references, rather than actual running programs.
- Fixed page loading latency; actual disk swapping and dirty-page writeback costs are not modeled.
- Optimal-inspired replacement uses per-process future references, not the true global future access sequence. It is an experimental approximation, not a practical online OS policy.
- Residency ratio is not a guarantee that the next required page is available.
- The scheduling weight and thrashing thresholds are heuristic choices.
- Future work could evaluate larger workloads, working-set estimates, adaptive scheduling weights and more realistic I/O costs.

## Conclusion

The project demonstrates how memory information can influence CPU scheduling and how suspension can reduce memory competition. Its contribution is the implementation and evaluation of a specific integrated scheduling heuristic against textbook baselines, rather than the invention of paging or thrashing control.
