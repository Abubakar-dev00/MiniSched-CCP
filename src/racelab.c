/*
 * MiniSched - CCP, Operating Systems, Lahore Garrison University
 * Group: Abubakar Imran (067), Arham (079), Hassan (066)
 * Instructor: Sir Haroon
 */
/*
 * racelab.c - Part D1: race condition on a shared counter.
 *
 * usage: racelab [--unsafe | --mutex | --atomic | --all] [-t threads] [-n increments]
 *
 * --unsafe : counter++ with no lock -> lost updates, wrong total
 * --mutex  : pthread_mutex around every increment
 * --atomic : C11 atomic_fetch_add
 * --all    : run the three and print a comparison table (default)
 */
#include <getopt.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { M_UNSAFE, M_MUTEX, M_ATOMIC };
static const char *NAMES[] = { "unsafe", "mutex", "atomic" };

static volatile long   c_unsafe;   /* volatile: each ++ is a real load+store */
static long            c_mutex;
static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
static atomic_long     c_atomic;
static long            iters = 1000000;
static int             mode;

static void *worker(void *arg)
{
    (void)arg;
    switch (mode) {
    case M_UNSAFE:
        for (long i = 0; i < iters; i++)
            c_unsafe = c_unsafe + 1;              /* load, add, store: not atomic */
        break;
    case M_MUTEX:
        for (long i = 0; i < iters; i++) {
            pthread_mutex_lock(&m);
            c_mutex++;
            pthread_mutex_unlock(&m);
        }
        break;
    case M_ATOMIC:
        for (long i = 0; i < iters; i++)
            atomic_fetch_add_explicit(&c_atomic, 1, memory_order_relaxed);
        break;
    }
    return NULL;
}

static double run(int md, int nthreads, long *result)
{
    mode = md;
    c_unsafe = 0; c_mutex = 0; atomic_store(&c_atomic, 0);
    pthread_t t[64];
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    for (int i = 0; i < nthreads; i++)
        if (pthread_create(&t[i], NULL, worker, NULL) != 0) {
            perror("pthread_create");
            exit(1);
        }
    for (int i = 0; i < nthreads; i++)
        pthread_join(t[i], NULL);
    clock_gettime(CLOCK_MONOTONIC, &b);
    *result = md == M_UNSAFE ? c_unsafe : md == M_MUTEX ? c_mutex : atomic_load(&c_atomic);
    return (double)(b.tv_sec - a.tv_sec) + (double)(b.tv_nsec - a.tv_nsec) / 1e9;
}

int main(int argc, char **argv)
{
    int nthreads = 4, which = -1;
    static const struct option opts[] = {
        { "unsafe", 0, 0, 'u' }, { "mutex", 0, 0, 'm' }, { "atomic", 0, 0, 'a' },
        { "all", 0, 0, 'A' },    { 0, 0, 0, 0 },
    };
    int o;
    while ((o = getopt_long(argc, argv, "t:n:", opts, NULL)) != -1) {
        switch (o) {
        case 'u': which = M_UNSAFE; break;
        case 'm': which = M_MUTEX; break;
        case 'a': which = M_ATOMIC; break;
        case 'A': which = -1; break;
        case 't': nthreads = atoi(optarg); break;
        case 'n': iters = atol(optarg); break;
        default:
            fprintf(stderr, "usage: %s [--unsafe|--mutex|--atomic|--all] [-t threads] "
                            "[-n increments]\n", argv[0]);
            return 2;
        }
    }
    if (nthreads < 1 || nthreads > 64 || iters < 1) {
        fprintf(stderr, "threads 1..64, increments >= 1\n");
        return 2;
    }
    long expected = (long)nthreads * iters;
    printf("D1 race lab: %d threads x %ld increments, expected total %ld\n", nthreads, iters,
           expected);
    printf("%-8s %14s %14s %10s %8s\n", "mode", "total", "lost", "time(s)", "correct");
    int bad = 0;
    for (int md = 0; md < 3; md++) {
        if (which >= 0 && md != which)
            continue;
        long got;
        double t = run(md, nthreads, &got);
        printf("%-8s %14ld %14ld %10.4f %8s\n", NAMES[md], got, expected - got, t,
               got == expected ? "yes" : "NO");
        if (md != M_UNSAFE && got != expected)
            bad = 1;
    }
    return bad;
}
