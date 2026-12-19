/*
 * MiniSched - CCP, Operating Systems, Lahore Garrison University
 * Group: Abubakar Imran (067), Arham (079), Hassan (066)
 * Instructor: Sir Haroon
 */
/*
 * policies.c - the five scheduling policies (Part C1).
 *
 * Tie-break rules (Part C4, also in README):
 *   - Equal burst / remaining time / priority -> FCFS: earlier arrival
 *     first, then earlier submission order (seq).
 *   - Round Robin: when a quantum expires at time t, every job that arrived
 *     at or before t is queued BEFORE the preempted job (done by the caller,
 *     which admits arrivals before re-queueing).
 *
 * Preemptive policies (SRTF, Priority) use a slice of one tick, so the
 * scheduler regains control at every tick and can preempt as soon as a
 * better job is ready. If the same job is picked again, no context switch
 * is counted and the Gantt chart merges the slices.
 */
#include "sched.h"

#include <stdio.h>
#include <string.h>

/* FCFS comparison: returns non-zero if job a should go before job b. */
static int fcfs_before(const struct job *a, const struct job *b)
{
    if (a->arrival != b->arrival)
        return a->arrival < b->arrival;
    return a->seq < b->seq;
}

/* Aging: a job's priority improves by 1 for every `aging` ticks it has
 * spent WAITING in the ready queue so far (time in system minus CPU time
 * received). The boost is never reset, so a starving job keeps climbing
 * until it wins, while jobs that get CPU time do not gain anything. */
int effective_priority(const struct sched_core *c, const struct job *j, double now)
{
    if (c->aging <= 0 || j->state == PS_NEW || j->state == PS_TERMINATED)
        return j->priority;
    double waited = (now - j->arrival) - (j->burst - j->remaining);
    if (waited < 0)
        waited = 0;
    int p = j->priority - (int)(waited / c->aging);
    return p < 0 ? 0 : p;
}

/* ---------------- FCFS ---------------- */
static int pick_fcfs(const struct sched_core *c, double now)
{
    (void)now;
    int best = -1;
    for (int i = 0; i < c->rqlen; i++)
        if (best < 0 || fcfs_before(&c->jobs[c->rq[i]], &c->jobs[c->rq[best]]))
            best = i;
    return best;
}

static long slice_to_end(const struct sched_core *c, const struct job *j)
{
    (void)c;
    return (long)j->remaining;
}

/* ---------------- SJF (non-preemptive) and SRTF ---------------- */
/* Both pick the ready job with the shortest remaining time; SJF runs it
 * to completion, SRTF only for one tick so it can be preempted. */
static int pick_shortest(const struct sched_core *c, double now)
{
    (void)now;
    int best = -1;
    for (int i = 0; i < c->rqlen; i++) {
        const struct job *a = &c->jobs[c->rq[i]];
        if (best < 0) {
            best = i;
            continue;
        }
        const struct job *b = &c->jobs[c->rq[best]];
        if (a->remaining < b->remaining ||
            (a->remaining == b->remaining && fcfs_before(a, b)))
            best = i;
    }
    return best;
}

static long slice_one(const struct sched_core *c, const struct job *j)
{
    (void)c;
    (void)j;
    return 1;
}

/* ---------------- Priority (preemptive, with aging) ---------------- */
static int pick_prio(const struct sched_core *c, double now)
{
    int best = -1, bestp = 0;
    for (int i = 0; i < c->rqlen; i++) {
        const struct job *a = &c->jobs[c->rq[i]];
        int pa = effective_priority(c, a, now);
        if (best < 0 || pa < bestp ||
            (pa == bestp && fcfs_before(a, &c->jobs[c->rq[best]]))) {
            best = i;
            bestp = pa;
        }
    }
    return best;
}

/* ---------------- Round Robin ---------------- */
static int pick_rr(const struct sched_core *c, double now)
{
    (void)now;
    return c->rqlen > 0 ? 0 : -1;       /* head of the FIFO queue */
}

static long slice_rr(const struct sched_core *c, const struct job *j)
{
    long q = c->quantum > 0 ? c->quantum : 1;
    return (long)j->remaining < q ? (long)j->remaining : q;
}

static const struct policy POLICIES[] = {
    { "fcfs", "First-Come First-Served (non-preemptive)", 0, pick_fcfs,     slice_to_end },
    { "sjf",  "Shortest Job First (non-preemptive)",      0, pick_shortest, slice_to_end },
    { "srtf", "Shortest Remaining Time First (preemptive)", 1, pick_shortest, slice_one },
    { "prio", "Priority (preemptive, aging)",             1, pick_prio,     slice_one },
    { "rr",   "Round Robin (quantum)",                    1, pick_rr,       slice_rr },
};

const struct policy *policy_find(const char *name)
{
    if (strcmp(name, "priority") == 0)
        name = "prio";
    for (size_t i = 0; i < sizeof POLICIES / sizeof POLICIES[0]; i++)
        if (strcmp(POLICIES[i].name, name) == 0)
            return &POLICIES[i];
    return NULL;
}

void policy_list(void)
{
    for (size_t i = 0; i < sizeof POLICIES / sizeof POLICIES[0]; i++)
        fprintf(stderr, "  %-5s %s\n", POLICIES[i].name, POLICIES[i].desc);
}
