---
geometry: margin=1.8cm
fontsize: 10pt
---

\docbanner{Analysis Report}{Complex Computing Problem: performance, speedup and synchronization results}{20 December 2026}

**Set-up.** Ubuntu 24.04, gcc 13.3, a 2-core virtual machine. Scheduling results come from
deterministic mode (`--det`, one vCPU, logical clock), so they are exact and repeatable; the
real-time runs use a 5 ms tick. Every number below can be regenerated with
`python3 tests/experiments.py` (raw data in `docs/data/results.json`). All times are in ticks.

# 1. Policy comparison

Workloads: **CPU-heavy** (6 jobs of 40-80 ticks) and **mixed** (3 long batch jobs, 3 medium,
8 short interactive jobs of 1-5 ticks, priorities 0-4). RR uses q = 4, Priority uses aging = 5.

**CPU-heavy workload** (makespan 345 ticks for every policy):

| Policy | Avg turnaround | Avg waiting | Avg response | Context switches |
|---|---:|---:|---:|---:|
| FCFS | 200.8 | 143.3 | 143.3 | 5 |
| SJF | 180.0 | 122.5 | 122.5 | 5 |
| SRTF | **174.3** | **116.8** | 94.3 | 6 |
| Priority (aging 5) | 205.3 | 147.8 | 104.8 | 12 |
| RR (q = 4) | 293.2 | 235.7 | **7.7** | 86 |

**Mixed workload** (makespan 184 ticks); the last two columns cover only the 8 short
interactive jobs (burst of 5 ticks or less):

| Policy | Avg turnaround | Avg waiting | Avg response | Context switches | Short jobs: waiting | Short jobs: response |
|---|---:|---:|---:|---:|---:|---:|
| FCFS | 113.1 | 99.9 | 99.9 | 13 | 108.9 | 108.9 |
| SJF | 71.2 | 58.1 | 58.1 | 13 | 45.9 | 45.9 |
| SRTF | **37.4** | **24.3** | **12.4** | 18 | **0.5** | **0.4** |
| Priority (aging 5) | 95.2 | 82.1 | 50.4 | 21 | 72.9 | 38.1 |
| RR (q = 4) | 68.5 | 55.4 | 16.1 | 48 | 20.4 | 17.1 |

Makespan is the same for every policy (100% utilization) because all policies are
work-conserving; only the *order* changes. Real-time mode with 2 vCPUs on the
mixed workload shows the same ranking (average wait / response: FCFS 38.9 / 38.4, SJF 14.7 /
14.2, SRTF 10.1 / 0.9, Priority 24.8 / 14.7, RR 21.1 / 5.6).

![Average waiting, response and context switches per policy (deterministic mode).](data/policies.png){width=100%}

**Interactive users** care about response time. **Round Robin** gives every job the CPU within
a few ticks without knowing burst lengths (response 7.7 on CPU-heavy vs 94-143 for the
others), so it suits time-sharing. SRTF gives even better response to short jobs (0.4), but
it needs the burst length in advance (only estimates exist in a real OS) and it starves long
jobs if short ones keep arriving. **Batch users** care about turnaround and throughput with few
context switches: **SJF/SRTF** minimise average turnaround (174 vs 293 for RR on CPU-heavy),
and FCFS/SJF need only 5 switches against 86 for RR. On a purely CPU-heavy load RR is the worst
choice for turnaround because every job is stretched until the end.

::: {.key title="Recommendation."}
Interactive (time-sharing) users: **Round Robin, q = 4**, best response without knowing burst
lengths. Batch users: **SJF / SRTF**, lowest turnaround with the fewest context switches.
:::

**Convoy effect (FCFS).** In V1, the 24-tick P1 is in front of two 3-tick jobs: average wait
17. The same jobs with the short ones first (V2) or SJF give 3; RR gives 5.67. In the mixed
workload the 4-tick job S3 arrives at t=5 and waits **90 ticks** behind L1 (50) and L2 (40):
short jobs average 108.9 ticks of waiting under FCFS against 0.5 under SRTF.

**Starvation (Priority without aging).** `starvation.wl` has one priority-9 job (LOW, 10
ticks) and ten priority-1 jobs that keep arriving every 6 ticks.

| Aging step (ticks per level) | 0 (no aging) | 1 | 2 | 5 | 10 |
|---|---:|---:|---:|---:|---:|
| LOW waiting = response | **80** | 9 | 18 | 45 | 80 |
| Average waiting (all jobs) | 15.45 | 17.27 | 17.09 | 16.91 | 15.45 |

Without aging LOW runs only when the stream of high-priority jobs ends (t=80); with a longer
stream it would wait forever. Aging raises LOW's effective priority by one level per *step*
ticks of waiting, so it reaches priority 0 and runs at t=9, 18 or 45. The cost is a slightly
higher average wait (high-priority jobs are delayed by 10 ticks once). A step of 10 is too slow
here: LOW would need 90 ticks of waiting, longer than the stream. We use a default of 5.

# 2. Round Robin quantum

![RR with quanta 1-16 (no switch cost). Context switches on a log scale.](data/quantum.png){width=100%}

| q | Mixed wait | resp | CS | wait, 1-tick CS cost | util, 1-tick CS cost | CPU-heavy resp | CS |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 52.0 | 4.4 | 175 | 123.6 | 51.3% | 1.7 | 335 |
| 2 | 52.7 | 8.6 | 91 | 89.6 | 66.9% | 3.3 | 168 |
| 4 | 55.4 | 16.1 | 48 | **75.6** | 79.3% | 7.7 | 86 |
| 8 | 63.1 | 28.3 | 30 | 76.9 | 86.0% | 16.3 | 44 |
| 16 | 71.1 | 46.5 | 20 | 81.2 | 90.2% | 35.0 | 23 |

A small quantum gives the best **response time** (4.4 at q=1) but the number of context
switches roughly halves each time q doubles (175 to 20). With zero switch cost average
waiting is lowest at small q because short jobs finish early; as q grows RR turns into FCFS
(in `many_short`, every burst is at most 5 ticks, so q=8 and q=16 give exactly the FCFS
result). Once a realistic **switch cost of 1 tick** is added, q=1 wastes half the CPU (51%
utilization) and waiting more than doubles. **We choose q = 4**: it gives the lowest waiting
with switch cost on the mixed workload (75.6), keeps response under about 16 ticks, keeps
utilization near 80% even with an expensive switch, and is longer than most interactive bursts
(1-5 ticks), so short jobs finish inside one quantum, matching the textbook rule that about
80% of CPU bursts should be shorter than the quantum.

::: {.key title="Chosen quantum: q = 4 ticks."}
Lowest waiting once a switch costs 1 tick (75.6), response about 16 ticks, about 80% CPU
utilization, and longer than most interactive bursts (1-5 ticks).
:::

**More vCPUs** (real time, RR, CPU-heavy): makespan 359.9 / 184.9 / 107.6 ticks and average
wait 248.6 / 94.4 / 22.3 for 1 / 2 / 4 vCPUs. With 4 vCPUs utilization drops to 80% because 6
long jobs cannot keep 4 CPUs equally busy at the end (load imbalance).

# 3. Threads and speedup (B4)

`parstats`: 10^6^ exponential waiting-time samples, 20 reduction passes (sum, mean, min, max,
standard deviation), best of 5 runs, after a warm-up that touches every page.

| Threads | Total (s) | Parallel part (s) | Measured speedup | Amdahl prediction | Karp-Flatt S |
|---:|---:|---:|---:|---:|---:|
| 1 | 0.0383 | 0.0297 | 1.00 | 1.00 | - |
| 2 | 0.0227 | 0.0150 | **1.69** | 1.63 | 0.19 |
| 4 | 0.0229 | 0.0150 | **1.67** | 2.39 | 0.46 |

![Measured speedup vs Amdahl's Law.](data/speedup.png){width=45%}

The serial part (generating the samples with one generator, creating/joining threads and
merging) measured **S = 0.224** of the 1-thread run. Amdahl's Law, speedup = 1 / (S + (1-S)/p),
predicts 1.63 for 2 threads and 2.39 for 4 threads. With 2 threads we measured 1.69, close to
the prediction (the parallel part itself sped up 1.98x). With 4 threads we measured only 1.67
instead of 2.39 because this machine has **only 2 cores**: four threads time-share two cores,
so the parallel part cannot get faster than with 2 threads, and the Karp-Flatt estimate of the
serial fraction jumps to 0.46, which is the signature of a hardware limit, not of more serial
code. Other sources of the gap: thread creation cost and memory bandwidth (the reduction reads
8 MB per pass, so it is partly memory-bound). Even on 4 cores the speedup could never exceed
1/S = 4.5, however many threads are used; to scale further the sample generation itself would
have to be parallelised (one generator per thread).

::: {.key title="Amdahl in one line."}
Measured serial fraction S = 0.22, so the speedup can never exceed 1/S = 4.5; on this 2-core
machine it levels off at about 1.7 from 2 threads onwards.
:::

# 4. Synchronization

| Part | What went wrong without protection | Primitive that fixed it | Cost of the fix |
|---|---|---|---|
| D1 counter | 4 threads x 10^6^ `counter++`: totals 1,986,076, 2,661,237 and 1,811,934 instead of 4,000,000 (33-55% of updates lost, the read-add-write steps interleave) | `pthread_mutex` (also C11 atomic) | mutex 0.31-0.37 s, atomic 0.059-0.062 s, unsafe 0.007-0.008 s: the mutex is ~45x slower than no lock and ~6x slower than the atomic under heavy contention |
| D2 buffer | without the semaphores the producer overwrites unread slots and the consumer reads empty ones; with the two `wait()`s swapped, the run deadlocked (watchdog: no progress for 3 s, produced 2, consumed 0) | semaphores `empty`/`full` + mutex; bonus: condition variables | a blocked side sleeps instead of spinning; checksum always correct |
| D3 stats table | readers could print a half-updated PCB row; with readers holding the lock in overlapping turns, one write waited **3.74 s** (writer starvation) | process-shared `pthread_rwlock` (reader preference); fix: `--writer-pref` | max writer wait 3.74 s to **0.30 s**, but readers now wait up to 0.6 s |
| D4 devices | each copy job held its left device and waited for the right one: deadlock within 1 s (all 5 jobs blocked) | resource ordering, or a semaphore allowing 4 jobs | ordering is unfair (copies J0 = 2065, J4 = 2069 vs about 4100 for J1-J3, because J0 and J4 both start with D0); the semaphore is fair (about 3342 each) and slightly faster |

**D2 measurements** (400 items, 500 us of work per item on the slow side):

| Buffer size | Fast producer, slow consumer | Slow producer, fast consumer | Equal speeds |
|---:|---|---|---|
| 1 | 0.204 s, producer blocked 399x | 0.207 s, consumer blocked 400x | 0.213 s, blocked 16x / 25x |
| 8 | 0.205 s, producer blocked 392x | 0.206 s, consumer blocked 399x | 0.202 s, blocked 0x / 1x |

The total time is always set by the slower side (400 x 0.5 ms = 0.2 s): a buffer cannot raise
throughput when one side is permanently slower, it only decides who sleeps. A bigger buffer
helps when the speeds are equal but jittery: it absorbs short bursts (size 1 blocked 41 times,
size 8 only once).

**Why swapping the two `wait()` calls deadlocks.** If the producer does `lock(mutex)` and then
`wait(empty)` while the buffer is full, it sleeps on `empty` **holding the mutex**. The
consumer must lock the same mutex before it can remove an item and `signal(empty)`, so it
blocks too: each waits for the other (hold-and-wait plus circular wait).

**Writer starvation and its fix.** With a reader-preference lock a new reader may enter as long
as any reader is inside. Two monitors whose read sections overlap keep the lock permanently
read-held, so the scheduler's write waited 3.74 s and the whole scheduler stalled (makespan
473 instead of about 100 ticks). The fix makes newly arriving readers wait while a writer is
waiting (`PTHREAD_RWLOCK_PREFER_WRITER_NONRECURSIVE_NP`): the writer's wait is bounded by one
read section (0.30 s). The cost is that readers now wait (up to 0.6 s), and with very long read
sections the total writer delay can still be large; the real cure is short read sections, which
is why `monitor` copies a snapshot and unlocks before printing.

**D4: which deadlock condition is broken.** Both fixes break **circular wait**. With resource
ordering every job locks the lower-numbered device first, so job 4 asks for D0 before D4 and
no cycle of "holds one, waits for next" can close. With the semaphore at most 4 jobs compete
for 5 devices, so by the pigeonhole principle at least one job always gets both devices.
Mutual exclusion, hold-and-wait and no preemption still hold in both versions.

**D5 verification.** The ThreadSanitizer build (`make tsan`) reports no data race in
minisched (RR, SRTF, Priority with 3-4 vCPUs, context-switch cost, FIFO submissions with a
size-1 buffer), racelab `--mutex`/`--atomic`, both buffers and both dining fixes; it does
report the race in racelab `--unsafe`, as it should. The stress test ran the 1000-job workload
20 times (all five policies, 4 vCPUs, 1 ms tick): every run finished, with 1000 finished =
1000 submitted, and the finished counter always matched.

::: {.key title="Summary."}
Every shared object has exactly one protecting primitive, a single lock order is used
everywhere, no lock is held while blocking, TSan reports no races, and 20 x 1000-job stress
runs never deadlocked.
:::
