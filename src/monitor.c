/*
 * MiniSched - CCP, Operating Systems, Lahore Garrison University
 * Group: Abubakar Imran (067), Arham (079), Hassan (066)
 * Instructor: Sir Haroon
 */
/*
 * monitor.c - separate process that maps the shared PCB table and prints
 * it (Part A3). It is a READER of the process-shared rwlock (Part D3).
 *
 * usage: monitor [-i interval_ms] [-n count] [-H hold_ms] [-q] [-a] [-w wait_s]
 *   -i  print every interval_ms (default 500)
 *   -n  stop after count prints (default: until the scheduler exits)
 *   -H  keep the read lock this long per read (readers-writers experiment)
 *   -q  quiet: one summary line per read instead of the full table
 *   -a  print all jobs (default: first 25)
 *   -w  wait up to wait_s seconds for minisched to create the table
 */
#include "common.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

static void sleep_ms(long ms)
{
    struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };
    while (nanosleep(&ts, &ts) < 0 && errno == EINTR)
        ;
}

static double wall_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}

int main(int argc, char **argv)
{
    long interval = 500, count = 0, hold = 0, waitsec = 5;
    int quiet = 0, all = 0, o;
    while ((o = getopt(argc, argv, "i:n:H:qaw:")) != -1) {
        switch (o) {
        case 'i': interval = atol(optarg); break;
        case 'n': count = atol(optarg); break;
        case 'H': hold = atol(optarg); break;
        case 'q': quiet = 1; break;
        case 'a': all = 1; break;
        case 'w': waitsec = atol(optarg); break;
        default:
            fprintf(stderr, "usage: %s [-i ms] [-n count] [-H hold_ms] [-q] [-a] [-w s]\n", argv[0]);
            return 2;
        }
    }

    int fd = -1;
    for (long t = 0; t <= waitsec * 10; t++) {
        fd = shm_open(MS_SHM_NAME, O_RDWR, 0);
        if (fd >= 0 || errno != ENOENT)
            break;
        sleep_ms(100);
    }
    if (fd < 0) {
        perror("monitor: shm_open " MS_SHM_NAME " (is minisched running?)");
        return 1;
    }
    /* PROT_WRITE is needed only because taking a read lock updates the
     * lock word; the monitor never changes any PCB field. */
    struct shm_table *T = mmap(NULL, sizeof *T, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (T == MAP_FAILED) {
        perror("monitor: mmap");
        close(fd);
        return 1;
    }
    close(fd);
    if (T->magic != MS_MAGIC) {
        fprintf(stderr, "monitor: shared segment not initialised\n");
        return 1;
    }

    static struct pcb_rec snap[MS_MAX_JOBS];
    long reads = 0;
    double max_wait = 0;
    for (;;) {
        double t0 = wall_ms();
        int e = pthread_rwlock_rdlock(&T->lock);
        if (e != 0) {
            fprintf(stderr, "monitor: rdlock failed (%d)\n", e);
            return 1;
        }
        double waited = wall_ms() - t0;
        if (waited > max_wait)
            max_wait = waited;
        int n = T->njobs, alive = T->scheduler_alive, ncpu = T->ncpus;
        double now = T->now;
        long fin = T->finished, cs = T->ctx_switches, writes = T->writes;
        long wmax = T->writer_max_wait_us;
        char pol[16];
        memcpy(pol, T->policy, sizeof pol);
        pol[15] = '\0';
        if (n > MS_MAX_JOBS)
            n = MS_MAX_JOBS;
        memcpy(snap, T->jobs, (size_t)n * sizeof snap[0]);
        if (hold > 0)
            sleep_ms(hold);                    /* reader stays inside */
        pthread_rwlock_unlock(&T->lock);
        reads++;

        if (quiet) {
            printf("[monitor %d] read#%ld t=%.1f finished=%ld/%d cs=%ld writes=%ld "
                   "writer-max-wait=%ldus reader-wait=%.1fms\n",
                   (int)getpid(), reads, now, fin, n, cs, writes, wmax, waited);
        } else {
            printf("\n--- MiniSched stats  policy=%s cpus=%d  t=%.2f  finished=%ld/%d  "
                   "ctx-switches=%ld  %s ---\n",
                   pol, ncpu, now, fin, n, cs, alive ? "running" : "scheduler exited");
            printf("%-10s %7s %-10s %4s %4s %7s %7s %7s %8s %8s %3s\n", "Job", "PID", "State",
                   "Prio", "Eff", "Arr", "Burst", "Remain", "First", "Compl", "CPU");
            int lim = all ? n : (n < 25 ? n : 25);
            for (int i = 0; i < lim; i++) {
                const struct pcb_rec *r = &snap[i];
                printf("%-10s %7d %-10s %4d %4d %7.1f %7.0f %7.0f %8.1f %8.1f %3d\n", r->label,
                       (int)r->pid, ms_state_name(r->state), r->priority, r->eff_priority,
                       r->arrival, r->burst, r->remaining, r->first_run, r->completion, r->cpu);
            }
            if (lim < n)
                printf("... %d more jobs (use -a)\n", n - lim);
        }
        fflush(stdout);
        if (!alive || (count > 0 && reads >= count))
            break;
        sleep_ms(interval);
    }
    printf("[monitor %d] done: %ld reads, max wait for read lock %.1f ms\n", (int)getpid(),
           reads, max_wait);
    munmap(T, sizeof *T);
    return 0;
}
