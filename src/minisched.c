/*
 * MiniSched - CCP, Operating Systems, Lahore Garrison University
 * Group: Abubakar Imran (067), Arham (079), Hassan (066)
 * Instructor: Sir Haroon
 */
/*
 * minisched.c - the MiniSched server.
 *
 *  Part A: forks one jobproc per job (fork + exec), talks to it over two
 *          ordinary pipes, publishes a PCB table in POSIX shared memory and
 *          accepts new jobs at run time through a named pipe (FIFO).
 *  Part B: a pool of N vCPU worker threads, per-thread counters in
 *          thread-local storage, clean shutdown, optional Amdahl run.
 *  Part C: five policies behind one function-pointer interface, metrics,
 *          Gantt chart, context-switch cost.
 *  Part D: mutex-protected scheduler state, --unsafe finished counter,
 *          semaphore bounded buffer between FIFO reader and admission,
 *          process-shared rwlock on the stats table.
 *
 * Lock order (never reversed): S.m  ->  T->lock (shared-memory rwlock).
 * No lock is ever held while blocked on a pipe read/write or a sleep.
 */
#include "bbuf.h"
#include "common.h"
#include "parstats.h"
#include "sched.h"

#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <poll.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define MAX_CPUS 8
#define SEG_IDLE (-1)
#define SEG_CS   (-2)

/* ------------------------------------------------------------------ */
/* configuration                                                       */
/* ------------------------------------------------------------------ */
static struct config {
    const struct policy *pol;
    int    quantum, aging, ncpus, det, cs_cost;
    long   tick_us;
    int    unsafe, bufsize, bufmode;
    double linger;
    int    delay_reap, writer_pref, keep_shm, quiet, gantt_max, parstats, no_fifo;
    const char *jobproc;
    const char *workload;
} C = {
    .pol = NULL, .quantum = 4, .aging = 5, .ncpus = 2, .det = 0, .cs_cost = 0,
    .tick_us = 10000, .unsafe = 0, .bufsize = 8, .bufmode = BB_SEM,
    .linger = 0, .delay_reap = 0, .writer_pref = 0, .keep_shm = 0, .quiet = 0,
    .gantt_max = 60, .parstats = 0, .no_fifo = 0, .jobproc = "./jobproc", .workload = NULL,
};

/* ------------------------------------------------------------------ */
/* scheduler state - everything in S is protected by S.m               */
/* ------------------------------------------------------------------ */
struct seg { int cpu, job; double s, e; };

static struct {
    pthread_mutex_t m;
    pthread_cond_t  cv;
    struct job      jobs[MS_MAX_JOBS];
    int             njobs;
    int             pending[MS_MAX_JOBS];   /* not yet arrived, sorted   */
    int             npend;
    int             rq[MS_MAX_JOBS];        /* ready queue (FIFO order)  */
    struct sched_core core;
    double          clock;                  /* logical clock (--det)     */
    int             running, nterm, interrupted;
    long            ctx;
    long            next_seq;
    long            submitted;              /* jobs received via FIFO    */
    double          last_activity;          /* wall seconds              */
    struct seg     *gantt;
    int             ng, gcap;
    int             glast[MAX_CPUS];
} S;

static atomic_int g_stop;                   /* stop flag (B3)            */

/* D1: shared counter of finished jobs; --unsafe updates it with no lock */
static long            g_finished;
static pthread_mutex_t g_fin_m = PTHREAD_MUTEX_INITIALIZER;

/* B2: per-vCPU counters in thread-local storage */
struct cpu_counters { long busy_ticks, ctx_switches, jobs_finished, slices; };
static __thread struct cpu_counters tls;

struct vcpu_arg { int id; struct cpu_counters out; };

static struct shm_table *T;                 /* shared PCB table (A3)     */
static int    g_fifo_fd = -1;
static struct bbuf BB;                      /* D2 bounded buffer         */
static double g_start_wall;

/* ------------------------------------------------------------------ */
/* small helpers                                                       */
/* ------------------------------------------------------------------ */
static double wall_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* Current time in ticks. Caller holds S.m (det mode reads S.clock). */
static double now_ticks(void)
{
    if (C.det)
        return S.clock;
    return (wall_s() - g_start_wall) * 1e6 / (double)C.tick_us;
}

static void sleep_us(long us)
{
    struct timespec ts = { us / 1000000, (us % 1000000) * 1000 };
    while (nanosleep(&ts, &ts) < 0 && errno == EINTR)
        ;
}

static int write_all(int fd, const char *s, size_t len)
{
    while (len > 0) {
        ssize_t w = write(fd, s, len);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        s += w;
        len -= (size_t)w;
    }
    return 0;
}

static ssize_t read_line(int fd, char *buf, size_t cap)
{
    size_t n = 0;
    while (n + 1 < cap) {
        char c;
        ssize_t r = read(fd, &c, 1);
        if (r == 0)
            return n == 0 ? 0 : (ssize_t)n;
        if (r < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (c == '\n')
            break;
        buf[n++] = c;
    }
    buf[n] = '\0';
    return (ssize_t)n + 1;
}

static void xclose(int fd, const char *what)
{
    if (fd >= 0 && close(fd) < 0)
        perror(what);
}

static void die(const char *what)
{
    perror(what);
    exit(1);
}

/* ------------------------------------------------------------------ */
/* Gantt chart (C3) - caller holds S.m                                 */
/* ------------------------------------------------------------------ */
static void gantt_add(int cpu, int job, double s, double e)
{
    if (e <= s)
        return;
    int li = S.glast[cpu];
    double tol = C.det ? 1e-9 : 0.25;          /* RT: absorb tiny timing gaps */
    if (li >= 0 && S.gantt[li].job == job && S.gantt[li].e >= s - tol) {
        S.gantt[li].e = e;                    /* merge with previous slice */
        return;
    }
    if (S.ng == S.gcap) {
        int ncap = S.gcap ? S.gcap * 2 : 256;
        struct seg *g = realloc(S.gantt, (size_t)ncap * sizeof *g);
        if (!g) {
            fprintf(stderr, "minisched: out of memory for Gantt chart\n");
            return;
        }
        S.gantt = g;
        S.gcap = ncap;
    }
    S.gantt[S.ng] = (struct seg){ cpu, job, s, e };
    S.glast[cpu] = S.ng++;
}

/* ------------------------------------------------------------------ */
/* shared-memory PCB table (A3) + rwlock writer side (D3)              */
/* caller holds S.m                                                    */
/* ------------------------------------------------------------------ */
static void pcb_fill(struct pcb_rec *r, const struct job *j, double now)
{
    r->pid = j->pid;
    r->state = j->state;
    r->priority = j->priority;
    r->eff_priority = effective_priority(&S.core, j, now);
    r->cpu = j->cpu;
    r->exit_code = j->exit_code;
    r->term_signal = j->term_signal;
    r->arrival = j->arrival;
    r->burst = j->burst;
    r->remaining = j->remaining;
    r->first_run = j->first_run;
    r->completion = j->completion;
    memcpy(r->label, j->label, MS_LABEL_LEN);
}

static void shm_publish(const struct job *j)
{
    if (!T)
        return;
    double t0 = wall_s();
    int e = pthread_rwlock_wrlock(&T->lock);
    if (e != 0) {
        fprintf(stderr, "minisched: rwlock_wrlock failed (%d)\n", e);
        return;
    }
    long waited = (long)((wall_s() - t0) * 1e6);
    T->writes++;
    T->writer_total_wait_us += waited;
    if (waited > T->writer_max_wait_us)
        T->writer_max_wait_us = waited;
    double now = now_ticks();
    if (j)
        pcb_fill(&T->jobs[j->id], j, now);
    T->njobs = S.njobs;
    T->now = now;
    T->ctx_switches = S.ctx;
    T->finished = S.nterm;
    pthread_rwlock_unlock(&T->lock);
}

static int shm_setup(void)
{
    shm_unlink(MS_SHM_NAME);                  /* stale segment from a crash */
    int fd = shm_open(MS_SHM_NAME, O_CREAT | O_EXCL | O_RDWR, 0666);
    if (fd < 0) {
        perror("shm_open");
        return -1;
    }
    if (ftruncate(fd, sizeof(struct shm_table)) < 0) {
        perror("ftruncate");
        close(fd);
        return -1;
    }
    void *p = mmap(NULL, sizeof(struct shm_table), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) {
        perror("mmap");
        close(fd);
        return -1;
    }
    xclose(fd, "minisched: close shm fd");      /* mapping stays valid */
    T = p;
    memset(T, 0, sizeof *T);

    pthread_rwlockattr_t a;
    if (pthread_rwlockattr_init(&a) != 0 ||
        pthread_rwlockattr_setpshared(&a, PTHREAD_PROCESS_SHARED) != 0) {
        fprintf(stderr, "minisched: cannot make process-shared rwlock\n");
        return -1;
    }
    /* glibc default = reader preference (writers can starve). The bonus
     * fix gives waiting writers priority over newly arriving readers. */
    pthread_rwlockattr_setkind_np(&a, C.writer_pref ? PTHREAD_RWLOCK_PREFER_WRITER_NONRECURSIVE_NP
                                                    : PTHREAD_RWLOCK_PREFER_READER_NP);
    if (pthread_rwlock_init(&T->lock, &a) != 0) {
        fprintf(stderr, "minisched: rwlock_init failed\n");
        return -1;
    }
    pthread_rwlockattr_destroy(&a);
    T->magic = MS_MAGIC;
    T->ncpus = C.ncpus;
    snprintf(T->policy, sizeof T->policy, "%s", C.pol->name);
    T->scheduler_alive = 1;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Part A1/A2: create a job process connected by two pipes             */
/* ------------------------------------------------------------------ */
static int spawn_job(struct job *j)
{
    int ctl[2], rep[2];
    /* O_CLOEXEC: the parent's pipe ends are not inherited by other jobs'
     * exec'd images, otherwise job B would keep job A's control pipe open
     * and A would never see EOF when minisched dies. */
    if (pipe2(ctl, O_CLOEXEC) < 0) {
        perror("minisched: pipe (control)");
        return -1;
    }
    if (pipe2(rep, O_CLOEXEC) < 0) {
        perror("minisched: pipe (reply)");
        close(ctl[0]);
        close(ctl[1]);
        return -1;
    }
    char burst[32], tick[32], ex[16], sg[16];
    snprintf(burst, sizeof burst, "%ld", (long)j->burst);
    snprintf(tick, sizeof tick, "%ld", C.det ? 0L : C.tick_us);
    snprintf(ex, sizeof ex, "%d", j->want_exit);
    snprintf(sg, sizeof sg, "%d", j->want_sig);
    char *argv[] = { "jobproc", j->label, burst, tick, ex, sg, NULL };

    pid_t pid = fork();
    if (pid < 0) {
        perror("minisched: fork");
        close(ctl[0]); close(ctl[1]); close(rep[0]); close(rep[1]);
        return -1;
    }
    if (pid == 0) {
        /* CHILD. Only async-signal-safe calls until exec, because the
         * parent may be multithreaded (jobs submitted at run time). */
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        struct sigaction sa;
        memset(&sa, 0, sizeof sa);
        sa.sa_handler = SIG_DFL;
        sigaction(SIGPIPE, &sa, NULL);        /* SIG_IGN would survive exec */
        close(ctl[1]);                        /* child never writes control */
        close(rep[0]);                        /* child never reads reply    */
        if (dup2(ctl[0], STDIN_FILENO) < 0 || dup2(rep[1], STDOUT_FILENO) < 0)
            _exit(126);
        if (ctl[0] != STDIN_FILENO)
            close(ctl[0]);
        if (rep[1] != STDOUT_FILENO)
            close(rep[1]);
        execv(C.jobproc, argv);
        static const char msg[] = "minisched(child): exec of jobproc failed\n";
        ssize_t w = write(STDERR_FILENO, msg, sizeof msg - 1);
        (void)w;
        _exit(127);
    }
    /* PARENT: close the ends that belong to the child. */
    xclose(ctl[0], "minisched: close control read end");
    xclose(rep[1], "minisched: close reply write end");
    j->pid = pid;
    j->ctl_fd = ctl[1];
    j->rep_fd = rep[0];
    return 0;
}

static void close_job_fds(struct job *j)
{
    xclose(j->ctl_fd, "minisched: close control pipe");
    xclose(j->rep_fd, "minisched: close reply pipe");
    j->ctl_fd = j->rep_fd = -1;
}

/* waitpid and store exit status (A1). Caller does NOT hold S.m. */
static void reap_job(struct job *j, int *exit_code, int *term_sig)
{
    int st;
    pid_t r;
    *exit_code = -1;
    *term_sig = 0;
    if (j->pid <= 0)
        return;
    do
        r = waitpid(j->pid, &st, 0);
    while (r < 0 && errno == EINTR);
    if (r < 0) {
        perror("minisched: waitpid");
        return;
    }
    if (WIFEXITED(st))
        *exit_code = WEXITSTATUS(st);
    else if (WIFSIGNALED(st))
        *term_sig = WTERMSIG(st);
}

/* RUN <slice> -> USED/DONE. Returns 1 done, 0 more work, -1 job died. */
static int run_slice(struct job *j, long slice, long remaining, long *used)
{
    char buf[64];
    int n = snprintf(buf, sizeof buf, "RUN %ld\n", slice);
    *used = 0;
    if (write_all(j->ctl_fd, buf, (size_t)n) < 0)
        return -1;                            /* EPIPE: child already gone */
    ssize_t r = read_line(j->rep_fd, buf, sizeof buf);
    if (r <= 0)
        return -1;                            /* EOF: child died mid-run   */
    if (strcmp(buf, "DONE") == 0) {
        *used = remaining;
        return 1;
    }
    long u, m;
    if (sscanf(buf, "USED %ld REMAINING %ld", &u, &m) == 2) {
        *used = u;
        return 0;
    }
    fprintf(stderr, "minisched: bad reply from %s: '%s'\n", j->label, buf);
    return -1;
}

/* ------------------------------------------------------------------ */
/* queues - caller holds S.m                                           */
/* ------------------------------------------------------------------ */
static void pending_insert(int id)
{
    const struct job *a = &S.jobs[id];
    int i = S.npend;
    while (i > 0) {
        const struct job *b = &S.jobs[S.pending[i - 1]];
        if (b->arrival < a->arrival || (b->arrival == a->arrival && b->seq < a->seq))
            break;
        S.pending[i] = S.pending[i - 1];
        i--;
    }
    S.pending[i] = id;
    S.npend++;
}

static void rq_push(int id, double now)
{
    struct job *j = &S.jobs[id];
    j->state = PS_READY;
    j->ready_since = now;
    S.rq[S.core.rqlen++] = id;
}

static int rq_take(int pos)
{
    int id = S.rq[pos];
    memmove(&S.rq[pos], &S.rq[pos + 1], (size_t)(S.core.rqlen - pos - 1) * sizeof(int));
    S.core.rqlen--;
    return id;
}

/* Move every job with arrival <= now from pending to the ready queue,
 * in (arrival, seq) order. */
static void admit_arrivals(double now)
{
    int k = 0;
    while (k < S.npend && S.jobs[S.pending[k]].arrival <= now + 1e-9) {
        int id = S.pending[k];
        if (S.jobs[id].failed) {              /* spawn failed: never runs */
            S.jobs[id].state = PS_TERMINATED;
            S.jobs[id].completion = S.jobs[id].arrival;
            S.nterm++;
        } else {
            rq_push(id, S.jobs[id].arrival);
        }
        shm_publish(&S.jobs[id]);
        k++;
    }
    if (k > 0) {
        memmove(S.pending, S.pending + k, (size_t)(S.npend - k) * sizeof(int));
        S.npend -= k;
    }
}

static int all_done(void)
{
    return S.npend == 0 && S.core.rqlen == 0 && S.running == 0 && S.nterm == S.njobs;
}

/* D1: the finished-jobs counter */
static void count_finished(void)
{
    if (C.unsafe) {
        volatile long *p = &g_finished;       /* read-modify-write, no lock */
        *p = *p + 1;
    } else {
        pthread_mutex_lock(&g_fin_m);
        g_finished++;
        pthread_mutex_unlock(&g_fin_m);
    }
}

static void timed_wait_ticks(double ticks)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    long us = C.det ? 50000 : (long)(ticks * (double)C.tick_us);
    if (us < 200)
        us = 200;
    if (us > 100000)
        us = 100000;
    ts.tv_nsec += (us % 1000000) * 1000;
    ts.tv_sec += us / 1000000 + ts.tv_nsec / 1000000000;
    ts.tv_nsec %= 1000000000;
    pthread_cond_timedwait(&S.cv, &S.m, &ts);
}

/* ------------------------------------------------------------------ */
/* Part B1: a vCPU worker thread                                       */
/* ------------------------------------------------------------------ */
static void *vcpu_main(void *argp)
{
    struct vcpu_arg *arg = argp;
    const int cpu = arg->id;
    int last = -1;                            /* job this CPU ran last */

    pthread_mutex_lock(&S.m);
    for (;;) {
        if (atomic_load(&g_stop))
            break;
        double now = now_ticks();
        admit_arrivals(now);

        int pos = S.core.rqlen > 0 ? C.pol->pick(&S.core, now) : -1;
        if (pos < 0) {
            if (all_done()) {
                if (C.no_fifo || wall_s() - S.last_activity >= C.linger) {
                    atomic_store(&g_stop, 1);
                    pthread_cond_broadcast(&S.cv);
                    break;
                }
                timed_wait_ticks(5);
                continue;
            }
            if (C.det && S.npend > 0 && S.running == 0) {
                /* logical clock: jump to the next arrival (CPU idle) */
                double na = S.jobs[S.pending[0]].arrival;
                if (na > S.clock) {
                    gantt_add(cpu, SEG_IDLE, S.clock, na);
                    S.clock = na;
                }
                continue;
            }
            double wait = 1;
            if (S.npend > 0) {
                wait = S.jobs[S.pending[0]].arrival - now;
                if (wait > 1)
                    wait = 1;
            }
            double t_idle = now;
            timed_wait_ticks(wait);
            if (!C.det)
                gantt_add(cpu, SEG_IDLE, t_idle, now_ticks());
            continue;
        }

        int id = rq_take(pos);
        struct job *j = &S.jobs[id];

        /* dispatcher: context switch when the CPU changes job */
        if (last != -1 && last != id) {
            tls.ctx_switches++;
            S.ctx++;
            if (C.cs_cost > 0) {
                double cs0 = now_ticks();
                j->state = PS_RUNNING;        /* reserved while switching */
                S.running++;
                if (C.det) {
                    S.clock += C.cs_cost;
                } else {
                    pthread_mutex_unlock(&S.m);
                    sleep_us((long)C.cs_cost * C.tick_us);
                    pthread_mutex_lock(&S.m);
                }
                S.running--;
                gantt_add(cpu, SEG_CS, cs0, now_ticks());
            }
        }
        double start = now_ticks();
        j->state = PS_RUNNING;
        j->cpu = cpu;
        if (j->first_run < 0)
            j->first_run = start;
        long slice = C.pol->slice(&S.core, j);
        long remaining = (long)j->remaining;
        S.running++;
        shm_publish(j);
        pthread_mutex_unlock(&S.m);

        /* ---- run the job: no lock held while blocked on the pipe ---- */
        long used;
        int rc = run_slice(j, slice, remaining, &used);
        int ex = -1, sig = 0;
        if (rc != 0) {
            close_job_fds(j);
            if (!C.delay_reap) {
                reap_job(j, &ex, &sig);
                j->reaped = 1;               /* only this thread touches it */
            }
            if (rc == 1)
                count_finished();
        }

        pthread_mutex_lock(&S.m);
        double end;
        if (C.det) {
            S.clock += (double)used;
            end = S.clock;
        } else {
            end = now_ticks();
        }
        tls.busy_ticks += used;
        tls.slices++;
        gantt_add(cpu, id, start, end > start ? end : start + (C.det ? 0 : 1e-6));
        j->remaining -= (double)used;
        S.running--;
        if (rc != 0) {
            j->state = PS_TERMINATED;
            j->completion = end;
            j->done_ok = (rc == 1);
            j->failed = (rc < 0);
            j->exit_code = ex;
            j->term_signal = sig;
            S.nterm++;
            if (rc == 1)
                tls.jobs_finished++;
        } else {
            admit_arrivals(end);              /* RR rule: arrivals first   */
            rq_push(id, end);                 /* then the preempted job    */
        }
        last = id;
        shm_publish(j);
        pthread_cond_broadcast(&S.cv);
    }
    pthread_mutex_unlock(&S.m);
    arg->out = tls;                           /* B2: export TLS counters */
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Part A4 + D2: FIFO reader (producer) and admission (consumer)       */
/* ------------------------------------------------------------------ */
static void *producer_main(void *unused)
{
    (void)unused;
    char acc[1024];
    size_t alen = 0;
    while (!atomic_load(&g_stop)) {
        struct pollfd p = { g_fifo_fd, POLLIN, 0 };
        int r = poll(&p, 1, 100);
        if (r < 0) {
            if (errno == EINTR)
                continue;
            perror("minisched: poll fifo");
            break;
        }
        if (r == 0)
            continue;
        ssize_t n = read(g_fifo_fd, acc + alen, sizeof acc - 1 - alen);
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN)
                continue;
            perror("minisched: read fifo");
            break;
        }
        alen += (size_t)n;
        char *nl;
        while ((nl = memchr(acc, '\n', alen)) != NULL) {
            *nl = '\0';
            if (nl != acc) {
                char *line = strdup(acc);
                if (line)
                    bbuf_put(&BB, line);       /* may block if buffer full */
            }
            size_t used = (size_t)(nl - acc) + 1;
            memmove(acc, nl + 1, alen - used);
            alen -= used;
        }
        if (alen == sizeof acc - 1) {
            fprintf(stderr, "minisched: over-long FIFO line dropped\n");
            alen = 0;
        }
    }
    bbuf_put(&BB, NULL);                      /* poison pill: stop consumer */
    return NULL;
}

static int parse_opts(char *tok, struct job *j)
{
    for (; tok; tok = strtok(NULL, " \t\r\n")) {
        if (strncmp(tok, "exit=", 5) == 0)
            j->want_exit = atoi(tok + 5);
        else if (strncmp(tok, "sig=", 4) == 0)
            j->want_sig = atoi(tok + 4);
        else
            return -1;
    }
    return 0;
}

static void job_init(struct job *j, const char *label, double arr, double burst, int prio)
{
    memset(j, 0, sizeof *j);
    snprintf(j->label, sizeof j->label, "%s", label);
    j->arrival = arr;
    j->burst = j->remaining = burst;
    j->priority = prio;
    j->first_run = j->completion = -1;
    j->state = PS_NEW;
    j->ctl_fd = j->rep_fd = -1;
    j->cpu = -1;
    j->exit_code = -1;
}

static void *consumer_main(void *unused)
{
    (void)unused;
    char *line;
    while ((line = bbuf_get(&BB)) != NULL) {
        char *name = strtok(line, " \t\r\n");
        char *sb = strtok(NULL, " \t\r\n");
        char *sp = strtok(NULL, " \t\r\n");
        long burst = sb ? strtol(sb, NULL, 10) : 0;
        long prio = sp ? strtol(sp, NULL, 10) : -1;
        struct job nj;
        if (!name || burst < 1 || prio < 0) {
            fprintf(stderr, "minisched: bad submission ignored\n");
            free(line);
            continue;
        }
        job_init(&nj, name, 0, (double)burst, (int)prio);
        if (parse_opts(strtok(NULL, " \t\r\n"), &nj) < 0) {
            fprintf(stderr, "minisched: bad submission options ignored\n");
            free(line);
            continue;
        }
        free(line);
        if (spawn_job(&nj) < 0)               /* fork + exec at once (B1) */
            nj.failed = 1;

        pthread_mutex_lock(&S.m);
        if (S.njobs >= MS_MAX_JOBS || atomic_load(&g_stop)) {
            pthread_mutex_unlock(&S.m);
            fprintf(stderr, "minisched: submission '%s' rejected (%s)\n", nj.label,
                    atomic_load(&g_stop) ? "shutting down" : "job table full");
            close_job_fds(&nj);
            int ex, sig;
            reap_job(&nj, &ex, &sig);
            continue;
        }
        int id = S.njobs++;
        nj.id = id;
        nj.seq = S.next_seq++;
        nj.arrival = now_ticks();
        S.jobs[id] = nj;
        pending_insert(id);
        S.submitted++;
        S.last_activity = wall_s();
        shm_publish(&S.jobs[id]);
        pthread_cond_broadcast(&S.cv);
        pthread_mutex_unlock(&S.m);
        if (!C.quiet)
            printf("[submit] %s burst=%ld prio=%ld admitted at t=%.2f\n", nj.label, burst,
                   prio, nj.arrival);
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* B3: signal thread (sigwait). Stopped with deferred cancellation.    */
/* ------------------------------------------------------------------ */
static void *signal_main(void *setp)
{
    sigset_t *set = setp;
    for (;;) {
        int sig;
        if (sigwait(set, &sig) != 0)          /* cancellation point */
            continue;
        int old;
        pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &old);
        pthread_mutex_lock(&S.m);
        S.interrupted = sig;
        atomic_store(&g_stop, 1);
        pthread_cond_broadcast(&S.cv);
        pthread_mutex_unlock(&S.m);
        fprintf(stderr, "\nminisched: caught signal %d, shutting down cleanly\n", sig);
        pthread_setcancelstate(old, NULL);
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* workload file                                                       */
/* ------------------------------------------------------------------ */
static int load_workload(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) {
        perror(path);
        return -1;
    }
    char line[256];
    int lineno = 0;
    while (fgets(line, sizeof line, f)) {
        lineno++;
        char *h = strchr(line, '#');
        if (h)
            *h = '\0';
        char *lab = strtok(line, " \t\r\n");
        if (!lab)
            continue;
        char *sa = strtok(NULL, " \t\r\n"), *sb = strtok(NULL, " \t\r\n"),
             *sp = strtok(NULL, " \t\r\n");
        char *e1, *e2, *e3;
        if (!sa || !sb || !sp) {
            fprintf(stderr, "%s:%d: expected 'label arrival burst priority'\n", path, lineno);
            fclose(f);
            return -1;
        }
        double arr = strtod(sa, &e1);
        long burst = strtol(sb, &e2, 10);
        long prio = strtol(sp, &e3, 10);
        if (*e1 || *e2 || *e3 || arr < 0 || burst < 1 || prio < 0) {
            fprintf(stderr, "%s:%d: bad numbers (arrival>=0, burst>=1, priority>=0)\n", path,
                    lineno);
            fclose(f);
            return -1;
        }
        if (S.njobs >= MS_MAX_JOBS) {
            fprintf(stderr, "%s: too many jobs (max %d)\n", path, MS_MAX_JOBS);
            fclose(f);
            return -1;
        }
        struct job *j = &S.jobs[S.njobs];
        job_init(j, lab, arr, (double)burst, (int)prio);
        if (parse_opts(strtok(NULL, " \t\r\n"), j) < 0) {
            fprintf(stderr, "%s:%d: unknown option (use exit=N or sig=N)\n", path, lineno);
            fclose(f);
            return -1;
        }
        j->id = S.njobs;
        j->seq = S.next_seq++;
        S.njobs++;
    }
    fclose(f);
    if (S.njobs == 0)
        fprintf(stderr, "%s: warning: no jobs\n", path);
    return 0;
}

/* ------------------------------------------------------------------ */
/* results (C2, C3, B2)                                                */
/* ------------------------------------------------------------------ */
static const char *status_str(const struct job *j, char *buf, size_t n)
{
    if (j->state != PS_TERMINATED)
        snprintf(buf, n, "not-run");
    else if (j->term_signal)
        snprintf(buf, n, "killed(sig %d)", j->term_signal);
    else if (j->exit_code >= 0)
        snprintf(buf, n, "exit %d%s", j->exit_code, j->done_ok ? "" : " (failed)");
    else if (j->failed && j->pid <= 0)
        snprintf(buf, n, "spawn-failed");
    else
        snprintf(buf, n, "unreaped");
    return buf;
}

static void print_gantt(void)
{
    printf("\nGantt chart (CS = context switch, idle = no ready job)\n");
    for (int c = 0; c < C.ncpus; c++) {
        int shown = 0, total = 0;
        printf("CPU%d: ", c);
        for (int i = 0; i < S.ng; i++) {
            const struct seg *g = &S.gantt[i];
            if (g->cpu != c)
                continue;
            total++;
            if (shown >= C.gantt_max)
                continue;
            const char *name = g->job == SEG_IDLE ? "idle" : g->job == SEG_CS ? "CS"
                                                            : S.jobs[g->job].label;
            if (C.det)
                printf("|%s %.0f-%.0f", name, g->s, g->e);
            else
                printf("|%s %.1f-%.1f", name, g->s, g->e);
            shown++;
        }
        printf("|");
        if (total > shown)
            printf(" ... (%d more segments)", total - shown);
        printf("\n");
    }
}

static double print_results(struct vcpu_arg *va)
{
    char st[32];
    printf("\n%-10s %7s %7s %4s %8s %8s %8s %8s %8s %3s  %s\n", "Job", "Arr", "Burst", "Prio",
           "First", "Compl", "TAT", "Wait", "Resp", "CPU", "Status");
    double sum_tat = 0, sum_wait = 0, sum_resp = 0, max_c = 0, min_a = -1;
    int n_ok = 0, n_bad = 0;
    for (int i = 0; i < S.njobs; i++) {
        const struct job *j = &S.jobs[i];
        double tat = j->completion - j->arrival;
        double wait = tat - j->burst;
        double resp = j->first_run - j->arrival;
        if (j->state == PS_TERMINATED && j->done_ok) {
            sum_tat += tat;
            sum_wait += wait;
            sum_resp += resp;
            n_ok++;
        } else {
            n_bad++;
        }
        if (j->completion > max_c)
            max_c = j->completion;
        if (min_a < 0 || j->arrival < min_a)
            min_a = j->arrival;
        if (C.quiet && i >= 20)
            continue;
        if (j->first_run < 0)
            printf("%-10s %7.2f %7.0f %4d %8s %8s %8s %8s %8s %3s  %s\n", j->label, j->arrival,
                   j->burst, j->priority, "-", j->state == PS_TERMINATED ? "-" : "-", "-", "-",
                   "-", "-", status_str(j, st, sizeof st));
        else
            printf("%-10s %7.2f %7.0f %4d %8.2f %8.2f %8.2f %8.2f %8.2f %3d  %s\n", j->label,
                   j->arrival, j->burst, j->priority, j->first_run, j->completion, tat,
                   j->done_ok ? wait : 0.0, resp, j->cpu, status_str(j, st, sizeof st));
    }
    if (C.quiet && S.njobs > 20)
        printf("... (%d more jobs not shown)\n", S.njobs - 20);

    double avg_wait = n_ok ? sum_wait / n_ok : 0;
    printf("AVERAGE  TAT=%.2f  WAIT=%.2f  RESP=%.2f  (over %d completed jobs, %d failed/killed)\n",
           n_ok ? sum_tat / n_ok : 0, avg_wait, n_ok ? sum_resp / n_ok : 0, n_ok, n_bad);

    long busy = 0;
    for (int c = 0; c < C.ncpus; c++)
        busy += va[c].out.busy_ticks;
    double span = max_c - (min_a < 0 ? 0 : min_a);
    double util = span > 0 ? 100.0 * (double)busy / (span * C.ncpus) : 0;
    printf("SUMMARY  makespan=%.2f ticks  busy=%ld ticks  CPU utilization=%.1f%%  "
           "throughput=%.4f jobs/tick", span, busy, util, span > 0 ? n_ok / span : 0);
    if (!C.det)
        printf(" (%.1f jobs/s)", span > 0 ? n_ok / (span * (double)C.tick_us / 1e6) : 0);
    printf("  context switches=%ld\n", S.ctx);

    if (!C.quiet)
        print_gantt();

    printf("\nPer-vCPU counters (thread-local storage)\n");
    printf("%-5s %10s %10s %10s %8s\n", "CPU", "busy", "ctx-sw", "finished", "slices");
    struct cpu_counters tot = { 0, 0, 0, 0 };
    for (int c = 0; c < C.ncpus; c++) {
        printf("%-5d %10ld %10ld %10ld %8ld\n", c, va[c].out.busy_ticks, va[c].out.ctx_switches,
               va[c].out.jobs_finished, va[c].out.slices);
        tot.busy_ticks += va[c].out.busy_ticks;
        tot.ctx_switches += va[c].out.ctx_switches;
        tot.jobs_finished += va[c].out.jobs_finished;
        tot.slices += va[c].out.slices;
    }
    printf("%-5s %10ld %10ld %10ld %8ld\n", "total", tot.busy_ticks, tot.ctx_switches,
           tot.jobs_finished, tot.slices);

    printf("\nfinished-jobs counter = %ld, jobs that replied DONE = %d -> %s%s\n", g_finished,
           n_ok, g_finished == n_ok ? "OK" : "MISMATCH",
           C.unsafe ? " (--unsafe: counter updated without a lock)" : "");
    printf("submitted via FIFO = %ld, total jobs = %d, terminated = %d\n", S.submitted, S.njobs,
           S.nterm);
    if (T)
        printf("shared table: %ld writes, writer wait max=%ld us total=%ld us\n", T->writes,
               T->writer_max_wait_us, T->writer_total_wait_us);
    return avg_wait;
}

/* ------------------------------------------------------------------ */
static void usage(const char *p)
{
    fprintf(stderr,
            "usage: %s [options] workload.wl\n"
            "  --policy P       fcfs | sjf | srtf | prio | rr      (default rr)\n"
            "  --quantum Q      RR quantum in ticks                (default 4)\n"
            "  --aging N        prio: priority improves by 1 every N waiting ticks, 0=off (default 5)\n"
            "  --cpus N         number of vCPU threads 1..%d       (default 2)\n"
            "  --det            deterministic: 1 vCPU, logical clock, no sleeping\n"
            "  --tick-ms MS     tick length in ms                  (default 10)\n"
            "  --tick-us US     tick length in microseconds\n"
            "  --cs-cost T      context-switch cost in ticks       (default 0)\n"
            "  --unsafe         update finished counter without lock (D1 demo)\n"
            "  --buf N          bounded buffer size                (default 8)\n"
            "  --buf-cv         use the condition-variable buffer (bonus)\n"
            "  --linger S       keep accepting FIFO jobs S seconds after the last job\n"
            "  --no-fifo        do not create the named pipe\n"
            "  --delay-reap S   do not waitpid until S seconds after the run (zombie demo)\n"
            "  --writer-pref    writer-preferring rwlock (fixes writer starvation)\n"
            "  --keep-shm       do not shm_unlink at exit\n"
            "  --jobproc PATH   path of the jobproc binary         (default ./jobproc)\n"
            "  --parstats       run the B4 parallel statistics after the run\n"
            "  --quiet          short output (no Gantt, first 20 jobs)\n"
            "  --gantt-max N    Gantt segments printed per CPU     (default 60)\n"
            "policies:\n",
            p, MAX_CPUS);
    policy_list();
    exit(2);
}

static void parse_args(int argc, char **argv)
{
    static const struct option opts[] = {
        { "policy", 1, 0, 'p' },   { "quantum", 1, 0, 'q' },   { "aging", 1, 0, 'a' },
        { "cpus", 1, 0, 'c' },     { "det", 0, 0, 'd' },       { "tick-ms", 1, 0, 't' },
        { "tick-us", 1, 0, 'T' },  { "cs-cost", 1, 0, 'x' },   { "unsafe", 0, 0, 'u' },
        { "buf", 1, 0, 'b' },      { "buf-cv", 0, 0, 'B' },    { "linger", 1, 0, 'l' },
        { "no-fifo", 0, 0, 'N' },  { "delay-reap", 1, 0, 'z' }, { "writer-pref", 0, 0, 'w' },
        { "keep-shm", 0, 0, 'k' }, { "jobproc", 1, 0, 'j' },   { "parstats", 0, 0, 'P' },
        { "quiet", 0, 0, 'Q' },    { "gantt-max", 1, 0, 'g' }, { "help", 0, 0, 'h' },
        { 0, 0, 0, 0 },
    };
    const char *pname = "rr";
    int o;
    while ((o = getopt_long(argc, argv, "h", opts, NULL)) != -1) {
        switch (o) {
        case 'p': pname = optarg; break;
        case 'q': C.quantum = atoi(optarg); break;
        case 'a': C.aging = atoi(optarg); break;
        case 'c': C.ncpus = atoi(optarg); break;
        case 'd': C.det = 1; break;
        case 't': C.tick_us = atol(optarg) * 1000; break;
        case 'T': C.tick_us = atol(optarg); break;
        case 'x': C.cs_cost = atoi(optarg); break;
        case 'u': C.unsafe = 1; break;
        case 'b': C.bufsize = atoi(optarg); break;
        case 'B': C.bufmode = BB_CV; break;
        case 'l': C.linger = atof(optarg); break;
        case 'N': C.no_fifo = 1; break;
        case 'z': C.delay_reap = atoi(optarg); break;
        case 'w': C.writer_pref = 1; break;
        case 'k': C.keep_shm = 1; break;
        case 'j': C.jobproc = optarg; break;
        case 'P': C.parstats = 1; break;
        case 'Q': C.quiet = 1; break;
        case 'g': C.gantt_max = atoi(optarg); break;
        default: usage(argv[0]);
        }
    }
    if (optind != argc - 1)
        usage(argv[0]);
    C.workload = argv[optind];
    C.pol = policy_find(pname);
    if (!C.pol) {
        fprintf(stderr, "unknown policy '%s'\n", pname);
        usage(argv[0]);
    }
    if (C.det)
        C.ncpus = 1;
    if (C.ncpus < 1 || C.ncpus > MAX_CPUS || C.quantum < 1 || C.aging < 0 || C.cs_cost < 0 ||
        C.tick_us < 1 || C.bufsize < 1) {
        fprintf(stderr, "invalid option value\n");
        usage(argv[0]);
    }
}

static void raise_fd_limit(int njobs)
{
    struct rlimit rl;
    if (getrlimit(RLIMIT_NOFILE, &rl) < 0)
        return;
    rlim_t want = (rlim_t)njobs * 2 + 256;
    if (rl.rlim_cur >= want)
        return;
    rl.rlim_cur = want < rl.rlim_max ? want : rl.rlim_max;
    if (setrlimit(RLIMIT_NOFILE, &rl) < 0)
        perror("minisched: setrlimit(NOFILE)");
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    parse_args(argc, argv);

    pthread_mutexattr_t ma;
    pthread_condattr_t ca;
    if (pthread_mutexattr_init(&ma) || pthread_mutex_init(&S.m, &ma) ||
        pthread_condattr_init(&ca) || pthread_condattr_setclock(&ca, CLOCK_MONOTONIC) ||
        pthread_cond_init(&S.cv, &ca))
        die("pthread init");
    for (int c = 0; c < MAX_CPUS; c++)
        S.glast[c] = -1;
    S.core.jobs = S.jobs;
    S.core.rq = S.rq;
    S.core.quantum = C.quantum;
    S.core.aging = C.aging;

    if (load_workload(C.workload) < 0)
        return 1;
    raise_fd_limit(S.njobs);

    /* SIGPIPE: a write to a dead job's pipe returns EPIPE instead of
     * killing the server. SIGINT/SIGTERM: blocked in every thread and
     * handled synchronously by the signal thread (sigwait). */
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = SIG_IGN;
    if (sigaction(SIGPIPE, &sa, NULL) < 0)
        die("sigaction");
    static sigset_t sigs;
    sigemptyset(&sigs);
    sigaddset(&sigs, SIGINT);
    sigaddset(&sigs, SIGTERM);
    if (pthread_sigmask(SIG_BLOCK, &sigs, NULL) != 0)
        die("pthread_sigmask");

    if (shm_setup() < 0)
        return 1;

    if (!C.no_fifo) {
        if (mkfifo(MS_FIFO_PATH, 0666) < 0 && errno != EEXIST)
            die("mkfifo " MS_FIFO_PATH);
        /* O_RDWR: open does not block waiting for a writer, and read never
         * sees EOF when a submit client closes its end. */
        g_fifo_fd = open(MS_FIFO_PATH, O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (g_fifo_fd < 0)
            die("open " MS_FIFO_PATH);
    }

    printf("MiniSched: policy=%s quantum=%d aging=%d cpus=%d mode=%s tick=%ldus cs-cost=%d "
           "jobs=%d pid=%d\n",
           C.pol->name, C.quantum, C.aging, C.ncpus, C.det ? "deterministic" : "real-time",
           C.tick_us, C.cs_cost, S.njobs, (int)getpid());

    /* A1 + B1: fork every workload job BEFORE any thread exists. */
    for (int i = 0; i < S.njobs; i++) {
        if (spawn_job(&S.jobs[i]) < 0) {
            fprintf(stderr, "minisched: job %s could not be started, skipped\n",
                    S.jobs[i].label);
            S.jobs[i].failed = 1;
        }
    }
    for (int i = 0; i < S.njobs; i++)
        pending_insert(i);
    pthread_mutex_lock(&S.m);
    for (int i = 0; i < S.njobs; i++)
        shm_publish(&S.jobs[i]);
    pthread_mutex_unlock(&S.m);

    if (bbuf_init(&BB, C.bufsize, C.bufmode) < 0)
        die("bbuf_init");

    g_start_wall = wall_s();
    S.last_activity = g_start_wall;
    pthread_t sig_tid, prod_tid, cons_tid, cpu_tid[MAX_CPUS];
    struct vcpu_arg va[MAX_CPUS];
    int e;
    if ((e = pthread_create(&sig_tid, NULL, signal_main, &sigs)) != 0) {
        fprintf(stderr, "pthread_create(signal): %s\n", strerror(e));
        return 1;
    }
    if (!C.no_fifo) {
        if ((e = pthread_create(&cons_tid, NULL, consumer_main, NULL)) != 0 ||
            (e = pthread_create(&prod_tid, NULL, producer_main, NULL)) != 0) {
            fprintf(stderr, "pthread_create(fifo): %s\n", strerror(e));
            return 1;
        }
    }
    for (int c = 0; c < C.ncpus; c++) {
        va[c].id = c;
        memset(&va[c].out, 0, sizeof va[c].out);
        if ((e = pthread_create(&cpu_tid[c], NULL, vcpu_main, &va[c])) != 0) {
            fprintf(stderr, "pthread_create(vcpu %d): %s\n", c, strerror(e));
            return 1;
        }
    }

    /* ---- B3: clean shutdown ---- */
    for (int c = 0; c < C.ncpus; c++)
        pthread_join(cpu_tid[c], NULL);
    atomic_store(&g_stop, 1);
    if (!C.no_fifo) {
        pthread_join(prod_tid, NULL);          /* sends poison pill */
        pthread_join(cons_tid, NULL);
    }
    pthread_cancel(sig_tid);                   /* deferred: acts in sigwait */
    pthread_join(sig_tid, NULL);

    /* Close every remaining pipe: unfinished jobs see EOF and exit. */
    for (int i = 0; i < S.njobs; i++)
        close_job_fds(&S.jobs[i]);
    if (C.delay_reap) {
        printf("\n[zombie demo] finished jobs are zombies now; reaping in %d s (parent pid %d)\n",
               C.delay_reap, (int)getpid());
        sleep((unsigned)C.delay_reap);
    }
    for (int i = 0; i < S.njobs; i++) {
        struct job *j = &S.jobs[i];
        if (j->pid > 0 && !j->reaped) {
            int ex, sig;
            reap_job(j, &ex, &sig);
            j->reaped = 1;
            if (j->state == PS_TERMINATED) {
                j->exit_code = ex;
                j->term_signal = sig;
            }
        }
    }
    if (C.delay_reap)
        printf("[zombie demo] all children reaped\n");

    if (S.interrupted)
        printf("\nRun interrupted by signal %d: partial results\n", S.interrupted);
    double avg_wait = print_results(va);

    if (C.parstats)
        parstats_run(1000000, 20, avg_wait > 0 ? avg_wait : 10.0);

    /* release resources */
    bbuf_destroy(&BB);
    if (g_fifo_fd >= 0) {
        xclose(g_fifo_fd, "minisched: close fifo");
        if (unlink(MS_FIFO_PATH) < 0)
            perror("minisched: unlink " MS_FIFO_PATH);
    }
    if (T) {
        pthread_rwlock_wrlock(&T->lock);
        T->scheduler_alive = 0;
        pthread_rwlock_unlock(&T->lock);
        if (munmap(T, sizeof *T) < 0)
            perror("minisched: munmap");
        if (!C.keep_shm && shm_unlink(MS_SHM_NAME) < 0)
            perror("minisched: shm_unlink");
    }
    free(S.gantt);
    pthread_mutex_destroy(&S.m);
    pthread_cond_destroy(&S.cv);
    return S.interrupted ? 130 : 0;
}
