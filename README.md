# MiniSched: a small job scheduler using processes, threads and synchronization

CCP, Operating Systems (Lahore Garrison University). Instructor: Sir Haroon.
Group: Abubakar Imran (067), Arham (079), Hassan (066). Language: C11 on Linux (gcc, POSIX, pthreads).

MiniSched is a small "mini operating system". Jobs arrive, each job runs as a real child
process (`jobproc`), and 1 to 8 worker threads (virtual CPUs) take jobs from a ready queue
and run them using a policy that can be switched with `--policy`.

## 1. Build

```bash
make            # builds all programs with -Wall -Wextra, no warnings
make test       # V1-V6 validation tests + edge cases + IPC/sync checks (30 checks, ~30 s)
make zombie     # A5 zombie and orphan demonstration (tests/zombie_orphan.sh)
make rwtest     # D3 two monitors reading while the scheduler writes
make stress     # D5 1000-job stress test, 20 runs (~30 s)
make tsan       # D5 build with -fsanitize=thread and run the threaded code
make asan       # development build with -fsanitize=address,undefined
make docs        # rebuild the PDF documents (needs pandoc + xelatex)
make clean
python3 tests/experiments.py   # re-runs every experiment of the analysis report
```

Tested on Ubuntu 24.04, gcc 13.3. Needs nothing beyond libc, pthreads, librt and libm
(plus python3 and matplotlib only for the optional experiment script).

## 2. Programs

| Program | Kind | What it does |
|---|---|---|
| `minisched` | main process | reads the workload, forks one `jobproc` per job, runs the vCPU threads and the scheduler, prints results |
| `jobproc` | one child per job (fork + exec) | does fake CPU work only when told `RUN <ticks>`; replies `USED n REMAINING m` or `DONE` |
| `monitor` | separate process | maps the shared PCB table (`/ms_stats`) and prints it (reader of the rwlock) |
| `submit` | small client | sends one job to a running `minisched` through the FIFO `/tmp/ms_cmd` |
| `parstats` | B4 | parallel statistics with 1, 2, 4 threads and Amdahl's Law |
| `racelab` | D1 | race condition lab: `--unsafe`, `--mutex`, `--atomic` |
| `bbtest` | D2 | bounded buffer experiments (sizes, speeds, `--cv`, `--swap` deadlock demo) |
| `dining` | D4 | 5 devices, 5 copy jobs: `--naive` (deadlock), `--order`, `--limit` |

## 3. Commands

```bash
./minisched --policy rr --quantum 4 --cpus 2 workloads/mixed.wl     # real-time mode
./minisched --det --policy srtf workloads/v3_srtf.wl                # deterministic run
./submit <name> <burst> <priority>                                  # while minisched runs
./monitor                                                           # in another terminal
```

`minisched` options (see `./minisched --help`):

| Option | Meaning | Default |
|---|---|---|
| `--policy fcfs\|sjf\|srtf\|prio\|rr` | scheduling policy | rr |
| `--quantum Q` | Round Robin quantum (ticks) | 4 |
| `--aging N` | priority improves by 1 for every N ticks spent waiting; 0 = no aging | 5 |
| `--cpus N` | number of vCPU threads (1..8) | 2 |
| `--det` | deterministic: 1 vCPU, logical clock, nothing sleeps | off |
| `--tick-ms MS` / `--tick-us US` | length of one tick | 10 ms |
| `--cs-cost T` | context-switch cost in ticks (shown as `CS` in the Gantt chart) | 0 |
| `--unsafe` | update the finished-jobs counter without a lock (D1) | off |
| `--buf N`, `--buf-cv` | bounded buffer size; condition-variable version | 8, semaphores |
| `--linger S` | keep accepting FIFO submissions S seconds after the last job | 0 |
| `--no-fifo` | do not create `/tmp/ms_cmd` | off |
| `--delay-reap S` | delay `waitpid` by S seconds (zombie demo) | 0 |
| `--writer-pref` | writer-preferring rwlock (fix for writer starvation) | off |
| `--jobproc PATH` | path of the jobproc binary (use a bad path to test exec failure) | ./jobproc |
| `--parstats` | run the B4 statistics after the run | off |
| `--quiet`, `--gantt-max N` | shorter output | |

A typical FIFO session (two terminals):

```bash
./minisched --policy prio --cpus 2 --linger 10 workloads/mixed.wl   # terminal 1
./monitor -i 1000                                                   # terminal 2
./submit urgent 3 0 ; ./submit report 20 6                          # terminal 2
```

## 4. Workload files

One job per line: `label arrival burst priority`. Lines starting with `#` are comments.
Two optional test hooks may follow: `exit=N` (the job exits with status N after its burst)
and `sig=N` (the job kills itself with signal N half way through its burst).

| File | Purpose |
|---|---|
| `v1_fcfs.wl` ... `v6_rr.wl` | mandatory validation tests V1-V6 |
| `cpu_heavy.wl` | CPU-heavy: 6 long jobs (40-80 ticks) |
| `many_short.wl` | 60 short jobs (1-5 ticks) |
| `mixed.wl` | long batch jobs + short interactive jobs, priorities 0-4 |
| `starvation.wl` | one low-priority job against a stream of high-priority jobs |
| `edge.wl` | simultaneous arrivals, one-tick job, non-zero exit, killed by signal, idle gap |
| `stress_1000.wl` | 1000 jobs for the stress test |

## 5. Tie-break rules (C4)

1. **Equal burst / remaining time / priority use FCFS**: the job that arrived earlier runs
   first; if arrival times are equal, the job that appears earlier in the workload file (or
   was submitted earlier) runs first. This applies to FCFS, SJF, SRTF and Priority.
2. **Round Robin**: when a quantum expires at time t, every job that arrived at or before t is
   put in the ready queue **before** the preempted job.
3. SRTF and Priority are preemptive at every tick: the running job is preempted only by a job
   that is strictly better (shorter remaining time / smaller effective priority). On a tie the
   running job keeps the CPU because it arrived earlier.
4. Priority: smaller number = higher priority. With aging, the effective priority of a job is
   `max(0, priority - floor(waited / aging))`, where `waited` is the total time the job has
   spent in the ready queue so far.
5. A context switch is counted when a CPU dispatches a job different from the one it ran
   last. Re-picking the same job (e.g. SRTF after one tick) is not a switch.

## 6. Pipes: why every unused end is closed (A2)

Each job has a control pipe (minisched writes, jobproc reads) and a reply pipe (jobproc
writes, minisched reads). Both are created before `fork`. After the fork the parent closes the
control read end and the reply write end, and the child closes the control write end and the
reply read end (then `dup2`s its two ends onto stdin/stdout). This matters because a reader
only sees end-of-file when **every** write end of the pipe is closed: if the child kept its
own copy of the control write end, `read()` in jobproc would block forever after minisched
died instead of returning 0, so the job would become an orphan that never exits; likewise if
minisched kept the reply write end, it would never see EOF when a job crashes. In the other
direction, a writer only gets `EPIPE`/`SIGPIPE` when no read end is open, so a stray read end
would let writes succeed into a pipe nobody reads until the buffer fills and the writer
blocks. The parent's ends are also created with `O_CLOEXEC`, otherwise every later job would
inherit them through `exec` and keep earlier jobs' pipes open. minisched ignores `SIGPIPE` and
treats `EPIPE` on write or EOF on read as "job died"; jobproc treats EOF on its control pipe
as "minisched is gone" and exits.

## 7. Threads (B1, B3)

**Why fork before creating threads (B1).** A child created by `fork()` in a multithreaded
program contains only a copy of the thread that called `fork`; the other threads vanish, but
any mutex they held stays locked forever in the child. So every workload job is forked
before any thread is created, and jobs submitted at run time are forked by the admission
thread, which calls only async-signal-safe functions (`close`, `dup2`, `sigaction`) before
`execv` replaces the whole image.

**Shutdown (B3).** vCPU threads use a stop flag (`atomic_int g_stop`) checked every time
they wake up; the FIFO producer sends a poison pill (NULL) to the admission consumer; the
signal thread waits in `sigwait`, which is a cancellation point, and is stopped with deferred
cancellation (`pthread_cancel` + `pthread_join`). Then all pipes are closed, every child is
reaped, the FIFO is unlinked and the shared memory is unmapped and `shm_unlink`ed. Ctrl-C
(SIGINT) and SIGTERM trigger the same path.

**Why asynchronous cancellation is dangerous here.** A thread cancelled asynchronously can be
killed at any instruction, for example while it holds the scheduler mutex or the
shared-memory rwlock or half way through updating a PCB record, which leaves the lock held
forever and the table inconsistent for every other thread and every monitor process. It can
also be killed inside `malloc` or `printf`, which are not async-cancel-safe and would corrupt
their internal state.

## 8. Tests

`make test` runs `tests/run_tests.sh`, which checks:

* V1-V6 in deterministic mode (waiting / turnaround / completion / averages exactly as in the
  slides);
* simultaneous arrivals, a one-tick job, a job that exits with status 3, a job killed by
  SIGKILL, an idle CPU gap, a failed `exec` (server does not crash), context-switch cost;
* SJF ties, priority aging, real-time mode with 2 vCPUs, FIFO submission, the monitor, the
  finished counter, FIFO/shared-memory clean-up;
* D1 lost updates, D2 bounded buffer (both versions), D2 swapped `wait()` deadlock, D4 naive
  deadlock and both fixes.

Other scripts: `tests/zombie_orphan.sh` (A5), `tests/rw_test.sh` (D3), `tests/stress.sh`
(D5, 20 x 1000 jobs), `tests/tsan.sh` (D5, ThreadSanitizer), `tests/experiments.py` (report).

Note for container environments: in the orphan test the exited jobprocs are adopted by PID 1.
On a normal Ubuntu system `systemd` reaps them immediately; in some containers PID 1 does not
reap, so they show as `<defunct>` (exited, not running). The script counts only live ones.

## 9. Source layout

```
src/common.h      shared-memory layout (PCB table), FIFO/shm names
src/sched.h       job struct, scheduler core, policy interface (function pointers)
src/policies.c    FCFS, SJF, SRTF, Priority+aging, RR
src/minisched.c   server: processes, pipes, shm, FIFO, vCPU pool, metrics, Gantt
src/jobproc.c     the job process
src/bbuf.[ch]     bounded buffer (semaphores + mutex; condition-variable version)
src/monitor.c     shared-memory reader
src/submit.c      FIFO client
src/parstats.[ch] B4 parallel statistics, parstats_main.c driver
src/racelab.c     D1      src/bbtest.c  D2      src/dining.c  D4
docs/             Analysis_Report.pdf, Design_Document.pdf, Contribution_Statement.pdf, README.pdf
docs/data/        measured results (results.json) and charts used in the report
docs/source/      Markdown sources, title page, style; build_docs.sh rebuilds the PDFs
```

## 10. Rules followed

Only the C standard library, POSIX and pthreads are used (plus the glibc extension
`pthread_rwlockattr_setkind_np` for the writer-preference bonus). No `system()` call is used
anywhere. The return value of every system call is checked (failures print a clear message; a failed fork, pipe or exec for one job never crashes the server).
