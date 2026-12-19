/*
 * MiniSched - CCP, Operating Systems, Lahore Garrison University
 * Group: Abubakar Imran (067), Arham (079), Hassan (066)
 * Instructor: Sir Haroon
 */
/*
 * common.h - definitions shared by minisched, monitor, submit and jobproc.
 *
 * The shared-memory PCB table (Part A3) holds plain structs only:
 * no pointers, because a pointer value is meaningless in another
 * process's address space.
 */
#ifndef MS_COMMON_H
#define MS_COMMON_H

#include <pthread.h>
#include <sys/types.h>

#define MS_SHM_NAME   "/ms_stats"
#define MS_FIFO_PATH  "/tmp/ms_cmd"
#define MS_MAX_JOBS   2048
#define MS_LABEL_LEN  16
#define MS_MAGIC      0x4D534348   /* "MSCH" */

/* Process states shown in the PCB table (Chapter 3 state diagram). */
enum ms_state { PS_NEW = 0, PS_READY, PS_RUNNING, PS_TERMINATED };

static inline const char *ms_state_name(int s)
{
    switch (s) {
    case PS_NEW:        return "new";
    case PS_READY:      return "ready";
    case PS_RUNNING:    return "running";
    case PS_TERMINATED: return "terminated";
    default:            return "?";
    }
}

/* One PCB record per job. Times are in ticks (double so that real-time
 * mode can keep fractions; deterministic mode only produces integers). */
struct pcb_rec {
    pid_t  pid;
    int    state;
    int    priority;       /* base priority (smaller = higher)            */
    int    eff_priority;   /* priority after aging                        */
    int    cpu;            /* vCPU that last ran it, -1 if none           */
    int    exit_code;      /* exit status if exited normally, else -1     */
    int    term_signal;    /* signal number if killed, else 0             */
    double arrival;
    double burst;
    double remaining;
    double first_run;      /* -1 until first dispatched                   */
    double completion;     /* -1 until terminated                         */
    char   label[MS_LABEL_LEN];
};

/* The whole shared segment. Protected by a process-shared rwlock:
 * minisched is the writer, any number of monitor processes are readers
 * (Part D3). */
struct shm_table {
    pthread_rwlock_t lock;
    int    magic;
    int    scheduler_alive;
    int    njobs;
    int    ncpus;
    char   policy[16];
    double now;
    long   finished;
    long   ctx_switches;
    /* writer-starvation instrumentation (Part D3) */
    long   writes;
    long   writer_max_wait_us;
    long   writer_total_wait_us;
    struct pcb_rec jobs[MS_MAX_JOBS];
};

#endif
