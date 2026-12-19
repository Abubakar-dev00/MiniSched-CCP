/*
 * MiniSched - CCP, Operating Systems, Lahore Garrison University
 * Group: Abubakar Imran (067), Arham (079), Hassan (066)
 * Instructor: Sir Haroon
 */
/*
 * dining.c - Part D4: dining philosophers with 5 shared devices.
 *
 * 5 devices D0..D4 in a ring. "copy" job i needs devices i and (i+1)%5
 * at the same time.
 *
 * usage: dining [--naive | --order | --limit] [-s seconds]
 *   --naive : take left then right -> circular wait -> deadlock.
 *             The watchdog prints "no progress for 3 s" and exits 3.
 *   --order : resource ordering, always lock the lower-numbered device
 *             first (breaks CIRCULAR WAIT)
 *   --limit : a counting semaphore lets at most 4 jobs compete
 *             (also breaks CIRCULAR WAIT: 4 jobs, 5 devices -> someone
 *             always gets both)
 */
#include <errno.h>
#include <getopt.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define N 5
enum { NAIVE, ORDER, LIMIT };

static pthread_mutex_t dev[N];
static sem_t           room;
static int             strategy = NAIVE;
static atomic_int      stop_flag;
static atomic_long     copies[N];
static atomic_long     progress;
static atomic_int      holding[N];   /* which device each job holds (-1 none) */

static void pause_us(long us)
{
    struct timespec ts = { 0, us * 1000 };
    while (nanosleep(&ts, &ts) < 0 && errno == EINTR)
        ;
}

static void *copy_job(void *arg)
{
    int i = (int)(long)arg;
    int left = i, right = (i + 1) % N;
    while (!atomic_load(&stop_flag)) {
        int first = left, second = right;
        if (strategy == ORDER && first > second) {   /* global order */
            first = right;
            second = left;
        }
        if (strategy == LIMIT)
            while (sem_wait(&room) < 0 && errno == EINTR)
                ;
        pthread_mutex_lock(&dev[first]);
        atomic_store(&holding[i], first);
        pause_us(500);           /* widen the window so deadlock shows quickly */
        pthread_mutex_lock(&dev[second]);
        /* ---- copy between the two devices ---- */
        atomic_fetch_add(&copies[i], 1);
        atomic_fetch_add(&progress, 1);
        pause_us(200);
        pthread_mutex_unlock(&dev[second]);
        pthread_mutex_unlock(&dev[first]);
        atomic_store(&holding[i], -1);
        if (strategy == LIMIT)
            sem_post(&room);
        pause_us(100);           /* "think" */
    }
    return NULL;
}

int main(int argc, char **argv)
{
    int secs = 5, o;
    static const struct option opts[] = {
        { "naive", 0, 0, 'n' }, { "order", 0, 0, 'o' }, { "limit", 0, 0, 'l' }, { 0, 0, 0, 0 },
    };
    while ((o = getopt_long(argc, argv, "s:", opts, NULL)) != -1) {
        switch (o) {
        case 'n': strategy = NAIVE; break;
        case 'o': strategy = ORDER; break;
        case 'l': strategy = LIMIT; break;
        case 's': secs = atoi(optarg); break;
        default:
            fprintf(stderr, "usage: %s [--naive|--order|--limit] [-s seconds]\n", argv[0]);
            return 2;
        }
    }
    static const char *names[] = { "naive", "resource-ordering", "semaphore(max 4)" };
    printf("D4 dining philosophers: 5 devices, 5 copy jobs, strategy=%s, %d s\n",
           names[strategy], secs);
    for (int i = 0; i < N; i++) {
        pthread_mutex_init(&dev[i], NULL);
        atomic_store(&holding[i], -1);
    }
    if (sem_init(&room, 0, N - 1) < 0) {
        perror("sem_init");
        return 1;
    }
    pthread_t t[N];
    for (long i = 0; i < N; i++)
        if (pthread_create(&t[i], NULL, copy_job, (void *)i) != 0) {
            perror("pthread_create");
            return 1;
        }

    /* watchdog (runs in main) */
    long last = -1;
    double still = 0;
    for (int tick = 0; tick < secs * 10; tick++) {
        pause_us(100000);
        long p = atomic_load(&progress);
        if (p == last) {
            still += 0.1;
            if (still >= 3.0) {
                printf("watchdog: no progress for 3 s -> DEADLOCK. Each job holds one device "
                       "and waits for its neighbour's:\n");
                for (int i = 0; i < N; i++)
                    printf("  job %d holds D%d, waits for D%d\n", i, atomic_load(&holding[i]),
                           (atomic_load(&holding[i]) + 1) % N);
                fflush(stdout);
                _exit(3);
            }
        } else {
            still = 0;
            last = p;
        }
    }
    atomic_store(&stop_flag, 1);
    for (int i = 0; i < N; i++)
        pthread_join(t[i], NULL);
    long total = 0;
    printf("copies per job:");
    for (int i = 0; i < N; i++) {
        printf(" J%d=%ld", i, atomic_load(&copies[i]));
        total += atomic_load(&copies[i]);
    }
    printf("  total=%ld  -> no deadlock\n", total);
    return 0;
}
