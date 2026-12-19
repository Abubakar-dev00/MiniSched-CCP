---
geometry: margin=2cm
fontsize: 10pt
---

\docbanner{Design Document}{Complex Computing Problem: architecture, data structures and synchronization design}{20 December 2026}

# 1. Architecture

```
                     +------------------------------------------------------------------+
 workload.wl ------> | minisched (one process)                                          |
                     |  main thread   : parse, fork all jobs, start/join threads, report|
                     |  signal thread : sigwait(SIGINT, SIGTERM) -> stop flag           |
 ./submit --FIFO---> |  producer thread --> bounded buffer --> admission thread         |
   /tmp/ms_cmd       |                     (sem empty/full      (fork + exec new job)   |
                     |                      + mutex)                                    |
                     |  vCPU 0..N-1   : ready queue (mutex S.m) -> pick() / slice()     |
                     +------------+-------------------^---------------------------------+
                                  | "RUN t"           | "USED n REMAINING m" / "DONE"
                     control pipe v                   | reply pipe   (one pair per job)
                     +--------------------------------+--+
                     | jobproc (one child process / job) |
                     +-----------------------------------+

 minisched --write--> POSIX shm "/ms_stats": PCB table + process-shared pthread_rwlock
 monitor (1..k processes) --read lock--> prints the table
```

MiniSched is one server process with five kinds of threads, one child process per job, and
two separate client programs. Every job goes through the states of the Chapter 3 diagram:
**new** (loaded, waiting for its arrival time), **ready** (in the ready queue), **running**
(a vCPU is executing a slice), **terminated** (DONE received or the process died).

# 2. Processes and IPC (Part A)

**Creating jobs (A1).** For every workload line `spawn_job()` creates two pipes with
`pipe2(O_CLOEXEC)`, then `fork()`s. The child resets its signal mask and `SIGPIPE`
disposition, closes the two ends it does not use, `dup2`s the control read end to stdin and
the reply write end to stdout, and calls `execv("./jobproc", ...)`. If `pipe`, `fork` or
`exec` fails, a clear message is printed, the job is marked *failed* and the server carries
on (an exec failure shows up as `exit 127 (failed)`). Every child is collected with
`waitpid` as soon as it terminates, and its exit status or terminating signal is stored and
printed. `--delay-reap` postpones `waitpid` to show zombies.

**Protocol (A2).** A vCPU writes `RUN <ticks>` on the control pipe and blocks on the reply
pipe. jobproc does that many ticks of work (sleeps `tick_us` per tick in real-time mode,
nothing in deterministic mode) and answers `USED n REMAINING m` or `DONE`. EOF on the reply
pipe or `EPIPE` on the control pipe means the job died. EOF on jobproc's control pipe means
minisched is gone, so jobproc exits (no orphans). All messages are short single lines.

**Shared PCB table (A3).** `shm_open("/ms_stats")` + `ftruncate` + `mmap(MAP_SHARED)`. The
segment is one `struct shm_table`: a process-shared `pthread_rwlock_t`, global counters
(policy, time, finished, context switches, writer-wait statistics) and an array of
`MS_MAX_JOBS = 2048` fixed-size `struct pcb_rec` (pid, state, priority, effective priority,
cpu, exit code, signal, arrival, burst, remaining, first run, completion, label as a
`char[16]`). There are no pointers in it because a pointer is an address in one process's
virtual address space and means nothing in another.

**Named pipe (A4).** minisched creates `/tmp/ms_cmd` with `mkfifo` and opens it `O_RDWR |
O_NONBLOCK` so that the open does not wait for a writer and `read` never returns EOF when a
client closes. `submit` opens it `O_WRONLY | O_NONBLOCK` (a clear error if no server is
running) and sends the whole line in one `write` smaller than `PIPE_BUF`, so concurrent
submissions are atomic and never interleave.

# 3. Threads (Part B)

| Thread | Count | Job | How it stops |
|---|---|---|---|
| main | 1 | forks all workload jobs, creates threads, joins them, reaps, prints results, cleans up | returns |
| signal | 1 | `sigwait` for SIGINT/SIGTERM, sets stop flag, wakes all | `pthread_cancel` (deferred; `sigwait` is a cancellation point) |
| producer | 1 | `poll`/`read` FIFO, split lines, `bbuf_put` | stop flag, then puts a NULL poison pill |
| admission (consumer) | 1 | `bbuf_get`, parse, fork+exec, add to pending list | receives the poison pill |
| vCPU | N (`--cpus`, default 2) | scheduler loop (section 4) | stop flag + condition broadcast |

vCPU threads are created once at start-up and receive their id through a `struct vcpu_arg`
(the struct also carries their results back after `pthread_join`). Per-CPU counters (busy
ticks, context switches, jobs finished, slices) live in `static __thread struct
cpu_counters tls`; no lock is needed because each thread only touches its own copy, which it
copies into its argument struct just before returning. Main prints the per-CPU table and the
total. All signals are blocked in every thread with `pthread_sigmask` before any thread is
created, so only the signal thread receives them, synchronously, with no async handler.

**B4.** `parstats` generates 10^6^ exponential waiting-time samples (serial), then computes
sum, average, min, max and standard deviation with 1, 2 and 4 threads (fork-join: each
thread reduces its own slice, main merges). It reports speedup, Amdahl's prediction from the
measured serial share, and the Karp-Flatt serial fraction.

# 4. Scheduler (Part C)

**Data structures** (all inside `S`, protected by `S.m`): the fixed array of `struct job`
(never reallocated, so a vCPU can safely use a pointer to its job while unlocked); a
*pending* list of job ids sorted by (arrival, seq); the *ready queue*, an array of ids in
FIFO order; the logical clock; the Gantt segment list.

**Policy interface (C1).** `struct policy { name; preemptive; pick(); slice(); }` in a
constant table; `--policy` selects one entry.

| Policy | `pick()` | `slice()` |
|---|---|---|
| FCFS | earliest (arrival, seq) | whole remaining burst |
| SJF | smallest remaining, ties FCFS | whole remaining burst (non-preemptive) |
| SRTF | smallest remaining, ties FCFS | 1 tick (preemption point every tick) |
| Priority + aging | smallest effective priority, ties FCFS | 1 tick |
| RR | head of the FIFO queue | min(quantum, remaining) |

**vCPU loop.** Lock `S.m`; read the time; move every pending job with `arrival <= now` to the
ready queue; `pick()`; if nothing is ready either jump the logical clock to the next arrival
(deterministic mode, recorded as `idle`), or `pthread_cond_timedwait` until the next arrival
or a submission. Otherwise remove the job, count a context switch if this CPU last ran a
different job (and charge `--cs-cost` ticks, shown as `CS`), set state *running*, record the
first-run time, compute the slice, publish the PCB, **unlock**, exchange `RUN`/reply over the
pipes, **lock** again, advance the clock (deterministic) or read the wall clock (real time),
add the Gantt segment, and either terminate the job or re-queue it. Before re-queueing,
arrivals up to the current time are admitted first, which implements the Round Robin rule.

**Time model.** Deterministic (`--det`): one vCPU, logical clock advanced by the ticks
actually used, jobproc never sleeps, so results are exact and repeatable (V1 to V6 pass
exactly). Real-time: ticks are real sleeps (default 10 ms) and metrics come from the
monotonic clock, in ticks with two decimals.

**Metrics (C2, C3).** For each job: arrival, first run, completion, turnaround = completion -
arrival, waiting = turnaround - burst, response = first run - arrival; averages over jobs
that completed their burst. Utilization = busy ticks / (makespan x CPUs); throughput = jobs /
makespan; context switches. A text Gantt chart per CPU merges consecutive slices of the same
job, e.g. `|P1 0-4|CS 4-5|P2 5-8|`.

# 5. Synchronization (Part D)

## 5.1 Shared objects and the primitive that protects each one

| Shared object | Shared by | Protection |
|---|---|---|
| job array, pending list, ready queue, logical clock, running/terminated counts, context-switch count, Gantt list | vCPU threads, admission thread, signal thread | `pthread_mutex_t S.m` + condition variable `S.cv` (new work / stop) |
| a job's pipe fds and its `remaining` while it is *running* | only the vCPU running it | ownership: the job is out of the ready queue, so no other thread can pick it |
| finished-jobs counter `g_finished` (D1) | vCPU threads | `pthread_mutex_t g_fin_m` (none with `--unsafe`); racelab compares mutex vs C11 `atomic_fetch_add` |
| stop flag `g_stop` | all threads | C11 `atomic_int` |
| bounded buffer slots, `in`, `out`, `count` (D2) | producer, admission thread | semaphores `empty` (= size) and `full` (= 0) + `pthread_mutex_t`; bonus version: mutex + `not_full`/`not_empty` condition variables |
| shared PCB table `/ms_stats` (D3) | minisched (writer), monitor processes (readers) | process-shared `pthread_rwlock_t` inside the segment (reader preference; `--writer-pref` for the fix) |
| per-vCPU counters | one thread each | none needed: thread-local storage (`__thread`) |
| FIFO `/tmp/ms_cmd` | submit clients, producer | kernel: each `write` < `PIPE_BUF` is atomic |
| 5 devices (D4, `dining`) | 5 copy-job threads | one mutex per device + resource ordering, or a counting semaphore of 4 |

## 5.2 Rules that keep it deadlock-free

1. **Single lock order**: `S.m` then the shm rwlock. The rwlock is only taken inside
   `shm_publish()`, called with `S.m` held; monitors take only the rwlock. No path takes them
   in the opposite order, so there is no cycle.
2. **No lock is held while blocked** on a pipe read or write, a sleep, `waitpid` or `fork`.
   The vCPU unlocks `S.m` before `RUN`, and the admission thread forks before locking.
3. The buffer always uses `wait(empty)` **before** `lock(mutex)` (the swapped order deadlocks;
   `bbtest --swap` shows it).
4. The finished counter mutex is a leaf lock (nothing else is taken while holding it).
5. Shutdown cannot hang: the producer polls with a 100 ms timeout, the consumer always
   receives the poison pill, the signal thread is cancelled in `sigwait`, and closing every
   control pipe makes every remaining jobproc exit.

Verification: ThreadSanitizer reports no race in any protected run (`make tsan`); 20 runs of
1000 jobs with 4 vCPUs finish without deadlock and with finished = submitted (`make stress`).
