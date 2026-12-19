/*
 * MiniSched - CCP, Operating Systems, Lahore Garrison University
 * Group: Abubakar Imran (067), Arham (079), Hassan (066)
 * Instructor: Sir Haroon
 */
/*
 * bbtest.c - Part D2 experiment driver for the bounded buffer.
 *
 * usage: bbtest [-s size] [-n items] [-p producer_us] [-c consumer_us] [--cv] [--swap]
 *
 * -p / -c : work time per item for producer / consumer (bigger = slower)
 * --cv    : condition-variable implementation (bonus)
 * --swap  : producer does lock(mutex) BEFORE wait(empty) -> deadlock demo.
 *           A watchdog prints "no progress for 3 s" and exits with status 3.
 */
#include "bbuf.h"

#include <getopt.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

static struct bbuf B;
static long n_items = 200, p_us = 0, c_us = 0;
static atomic_long produced, consumed;

/* Busy-wait for `us` microseconds: simulates work precisely (nanosleep has
 * millisecond-level granularity on many VMs). */
static void spin_us(long us)
{
    if (us <= 0)
        return;
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    do
        clock_gettime(CLOCK_MONOTONIC, &b);
    while ((b.tv_sec - a.tv_sec) * 1000000L + (b.tv_nsec - a.tv_nsec) / 1000 < us);
}

static void *producer(void *a)
{
    (void)a;
    for (long i = 1; i <= n_items; i++) {
        spin_us(p_us);                       /* "read the next submission" */
        bbuf_put(&B, (void *)i);
        atomic_fetch_add(&produced, 1);
    }
    return NULL;
}

static void *consumer(void *a)
{
    long *sum = a;
    for (long i = 0; i < n_items; i++) {
        long v = (long)bbuf_get(&B);
        *sum += v;
        spin_us(c_us);                       /* "admit the job" */
        atomic_fetch_add(&consumed, 1);
    }
    return NULL;
}

static void *watchdog(void *a)
{
    (void)a;
    long last = -1;
    int still = 0;                           /* in units of 100 ms */
    for (;;) {
        struct timespec ts = { 0, 100000000L };
        nanosleep(&ts, NULL);
        long now = atomic_load(&produced) + atomic_load(&consumed);
        if (now == 2 * n_items)
            return NULL;
        still = (now == last) ? still + 1 : 0;
        last = now;
        if (still >= 30) {
            printf("watchdog: no progress for 3 s -> DEADLOCK (produced=%ld consumed=%ld, "
                   "buffer full, producer holds the mutex while waiting on 'empty')\n",
                   atomic_load(&produced), atomic_load(&consumed));
            fflush(stdout);
            _exit(3);
        }
    }
}

int main(int argc, char **argv)
{
    int size = 8, mode = BB_SEM, swap = 0, o;
    static const struct option opts[] = { { "cv", 0, 0, 'v' }, { "swap", 0, 0, 'w' }, { 0, 0, 0, 0 } };
    while ((o = getopt_long(argc, argv, "s:n:p:c:", opts, NULL)) != -1) {
        switch (o) {
        case 's': size = atoi(optarg); break;
        case 'n': n_items = atol(optarg); break;
        case 'p': p_us = atol(optarg); break;
        case 'c': c_us = atol(optarg); break;
        case 'v': mode = BB_CV; break;
        case 'w': swap = 1; break;
        default:
            fprintf(stderr, "usage: %s [-s size] [-n items] [-p us] [-c us] [--cv] [--swap]\n",
                    argv[0]);
            return 2;
        }
    }
    if (bbuf_init(&B, size, mode) < 0) {
        fprintf(stderr, "bbuf_init failed\n");
        return 1;
    }
    B.swapped = swap;
    long sum = 0;
    pthread_t tp, tc, tw;
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    if (pthread_create(&tw, NULL, watchdog, NULL) || pthread_create(&tc, NULL, consumer, &sum) ||
        pthread_create(&tp, NULL, producer, NULL)) {
        perror("pthread_create");
        return 1;
    }
    pthread_join(tp, NULL);
    pthread_join(tc, NULL);
    clock_gettime(CLOCK_MONOTONIC, &b);      /* stop timing before watchdog */
    pthread_join(tw, NULL);
    double t = (double)(b.tv_sec - a.tv_sec) + (double)(b.tv_nsec - a.tv_nsec) / 1e9;
    long expect = n_items * (n_items + 1) / 2;
    printf("%-4s size=%-3d items=%ld prod=%ldus cons=%ldus  time=%.3fs  producer-blocked=%ld  "
           "consumer-blocked=%ld  checksum %s\n",
           mode == BB_SEM ? "sem" : "cv", size, n_items, p_us, c_us, t, B.prod_blocked,
           B.cons_blocked, sum == expect ? "OK" : "WRONG");
    bbuf_destroy(&B);
    return sum == expect ? 0 : 1;
}
