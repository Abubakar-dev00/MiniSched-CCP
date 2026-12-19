/*
 * MiniSched - CCP, Operating Systems, Lahore Garrison University
 * Group: Abubakar Imran (067), Arham (079), Hassan (066)
 * Instructor: Sir Haroon
 */
/*
 * sched.h - scheduler core types and the policy interface (Part C1).
 *
 * Every policy is one entry in a table of function pointers:
 *   pick()  : choose which ready job runs next (returns its position in
 *             the ready queue, -1 if the queue is empty)
 *   slice() : how many ticks the chosen job may run before the scheduler
 *             gets control back (the preemption point)
 */
#ifndef MS_SCHED_H
#define MS_SCHED_H

#include <sys/types.h>
#include "common.h"

struct job {
    int    id;             /* index in the jobs array                     */
    long   seq;            /* submission order, FCFS tie-break            */
    char   label[MS_LABEL_LEN];
    double arrival, burst, remaining;
    int    priority;
    double first_run, completion, ready_since;
    int    state;          /* enum ms_state                                */
    pid_t  pid;
    int    ctl_fd;         /* write end of control pipe (parent side)     */
    int    rep_fd;         /* read end of reply pipe (parent side)        */
    int    cpu;
    int    done_ok;        /* 1 if jobproc replied DONE                   */
    int    failed;         /* fork/exec/pipe failure or died mid-run      */
    int    exit_code;      /* -1 unless exited normally                    */
    int    term_signal;
    int    reaped;
    int    want_exit;      /* test hooks passed to jobproc                */
    int    want_sig;
};

struct sched_core {
    struct job *jobs;
    int        *rq;        /* ready queue: job ids in FIFO order          */
    int         rqlen;
    int         quantum;   /* RR quantum in ticks                         */
    int         aging;     /* priority improves by 1 every `aging` ticks  */
};

struct policy {
    const char *name;
    const char *desc;
    int         preemptive;
    int  (*pick)(const struct sched_core *c, double now);
    long (*slice)(const struct sched_core *c, const struct job *j);
};

const struct policy *policy_find(const char *name);
void                 policy_list(void);
int effective_priority(const struct sched_core *c, const struct job *j, double now);

#endif
