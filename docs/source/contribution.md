---
geometry: margin=2.2cm
fontsize: 11pt
---

\docbanner{Contribution Statement}{Complex Computing Problem: group members and division of work}{20 December 2026}

# Group members

| # | Name | Roll no. | Section | Signature |
|---|---|---|---|---|
| 1 | Abubakar Imran | 067 | B | \includegraphics[height=0.85cm]{source/sig/sig_abubakar.png} |
| 2 | Arham | 079 | B | \includegraphics[height=0.85cm]{source/sig/sig_arham.png} |
| 3 | Hassan | 066 | B | \includegraphics[height=0.85cm]{source/sig/sig_hassan.png} |

# Division of work

| Area | Files | Main author | Reviewed / tested by |
|---|---|---|---|
| Part A: fork/exec, pipes, PCB shared memory, FIFO, zombie/orphan test | `src/minisched.c` (spawn, run_slice, shm), `src/jobproc.c`, `src/monitor.c`, `src/submit.c`, `tests/zombie_orphan.sh` | Abubakar Imran | Arham |
| Part B: vCPU thread pool, TLS counters, shutdown, Amdahl | `src/minisched.c` (vcpu_main, signal thread, shutdown), `src/parstats.c` | Arham | Abubakar Imran |
| Part C: policy interface, 5 policies, metrics, Gantt chart, V1-V6 tests | `src/sched.h`, `src/policies.c`, `src/minisched.c` (results), `tests/run_tests.sh`, `workloads/` | Hassan | Arham |
| Part D: race lab, bounded buffer, readers-writers, dining philosophers, TSan, stress | `src/racelab.c`, `src/bbuf.*`, `src/bbtest.c`, `src/dining.c`, `tests/rw_test.sh`, `tests/tsan.sh`, `tests/stress.sh` | Abubakar Imran, Arham | Hassan |
| Design document, analysis report, experiments, README | `docs/`, `tests/experiments.py`, `README.md` | all members | all members |

# Percentage contribution

| Member | Share |
|---|---:|
| Abubakar Imran | 33.33 % |
| Arham | 33.33 % |
| Hassan | 33.33 % |

# Declaration

We declare that this submission is the work of our group, that every member contributed
to it through commits in our Git repository, and that each of us can explain the whole
implementation: processes and IPC, threads, scheduling and synchronization.

| Abubakar Imran (067) | Arham (079) | Hassan (066) |
|:---:|:---:|:---:|
| \includegraphics[height=1.3cm]{source/sig/sig_abubakar.png} | \includegraphics[height=1.3cm]{source/sig/sig_arham.png} | \includegraphics[height=1.3cm]{source/sig/sig_hassan.png} |
