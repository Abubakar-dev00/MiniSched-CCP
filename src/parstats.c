/*
 * MiniSched - CCP, Operating Systems, Lahore Garrison University
 * Group: Abubakar Imran (067), Arham (079), Hassan (066)
 * Instructor: Sir Haroon
 */
/*
 * parstats.c - Part B4: data parallelism and Amdahl's Law.
 *
 * Serial part  : generating the samples (one thread) + creating/joining
 *                threads + merging partial results.
 * Parallel part: each thread reduces its own slice of the array
 *                (sum, min, max, sum of squares).
 *
 * From the measured times we compute
 *   speedup  Sp = T(1) / T(p)
 *   serial fraction estimated from the speedup (Karp-Flatt):
 *            S  = (p / Sp - 1) / (p - 1)
 *   and Amdahl's prediction using the measured serial share
 *            Sp_pred = 1 / (S_meas + (1 - S_meas) / p)
 */
#include "parstats.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

struct part {
    const double *a;
    long   lo, hi;
    int    reps;
    double sum, sumsq, min, max;     /* results, written only by owner */
};

static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static void *reduce_part(void *arg)
{
    struct part *p = arg;
    for (int r = 0; r < p->reps; r++) {
        double s = 0, sq = 0, mn = INFINITY, mx = -INFINITY;
        for (long i = p->lo; i < p->hi; i++) {
            double v = p->a[i];
            s += v;
            sq += v * v;
            if (v < mn) mn = v;
            if (v > mx) mx = v;
        }
        p->sum = s; p->sumsq = sq; p->min = mn; p->max = mx;
    }
    return NULL;
}

/* xorshift64* - small deterministic generator (no shared state). */
static double uniform01(unsigned long long *s)
{
    *s ^= *s >> 12; *s ^= *s << 25; *s ^= *s >> 27;
    return (double)((*s * 2685821657736338717ULL) >> 11) / 9007199254740992.0;
}

int parstats_run(long n, int reps, double mean)
{
    if (n <= 0 || reps <= 0)
        return -1;
    if (mean <= 0)
        mean = 10.0;
    const int threads[] = { 1, 2, 4 };
    double t_total[3], t_par[3];
    double sum = 0, avg = 0, mx = 0, mn = 0, sd = 0;

    double *a = malloc((size_t)n * sizeof *a);
    if (!a) {
        perror("parstats: malloc");
        return -1;
    }

    /* warm-up: touch every page once so that page faults are not charged
     * to the first (1-thread) measurement */
    for (long i = 0; i < n; i++)
        a[i] = 0.0;

    for (int k = 0; k < 3; k++) {
      int p = threads[k];
      t_total[k] = t_par[k] = 1e30;
      for (int trial = 0; trial < 5; trial++) {     /* best of 5 */
        double t0 = now_s();
        /* ---- serial part: generate samples ---- */
        unsigned long long seed = 0x9E3779B97F4A7C15ULL;
        for (long i = 0; i < n; i++)
            a[i] = -mean * log(1.0 - uniform01(&seed));
        double t1 = now_s();

        /* ---- parallel part: fork ---- */
        pthread_t tid[4];
        struct part parts[4];
        long chunk = n / p;
        for (int t = 0; t < p; t++) {
            parts[t] = (struct part){ a, t * chunk, (t == p - 1) ? n : (t + 1) * chunk,
                                      reps, 0, 0, 0, 0 };
            int e = pthread_create(&tid[t], NULL, reduce_part, &parts[t]);
            if (e != 0) {
                fprintf(stderr, "parstats: pthread_create failed (%d)\n", e);
                free(a);
                return -1;
            }
        }
        /* ---- join ---- */
        for (int t = 0; t < p; t++)
            pthread_join(tid[t], NULL);
        double t2 = now_s();

        /* ---- serial part: merge partial results ---- */
        double s = 0, sq = 0, lo = INFINITY, hi = -INFINITY;
        for (int t = 0; t < p; t++) {
            s += parts[t].sum; sq += parts[t].sumsq;
            if (parts[t].min < lo) lo = parts[t].min;
            if (parts[t].max > hi) hi = parts[t].max;
        }
        double t3 = now_s();
        if (t3 - t0 < t_total[k]) {
            t_total[k] = t3 - t0;
            t_par[k] = t2 - t1;
        }
        sum = s; avg = s / (double)n; mx = hi; mn = lo;
        sd = sqrt(sq / (double)n - avg * avg);
      }
    }
    free(a);

    double s_meas = (t_total[0] - t_par[0]) / t_total[0];
    printf("\n=== Part B4: parallel statistics over %ld waiting-time samples (x%d passes, best of 5) ===\n",
           n, reps);
    printf("sum=%.1f  avg=%.3f  min=%.4f  max=%.3f  stddev=%.3f\n", sum, avg, mn, mx, sd);
    printf("measured serial fraction (generation + merge) S_meas = %.3f\n", s_meas);
    printf("%-8s %10s %10s %9s %10s %12s\n", "threads", "total(s)", "parallel", "speedup",
           "Amdahl", "S(KarpFlatt)");
    for (int k = 0; k < 3; k++) {
        int p = threads[k];
        double sp = t_total[0] / t_total[k];
        double pred = 1.0 / (s_meas + (1.0 - s_meas) / p);
        if (p == 1)
            printf("%-8d %10.4f %10.4f %9.2f %10.2f %12s\n", p, t_total[k], t_par[k], sp, pred, "-");
        else
            printf("%-8d %10.4f %10.4f %9.2f %10.2f %12.3f\n", p, t_total[k], t_par[k], sp, pred,
                   ((double)p / sp - 1.0) / (p - 1));
    }
    return 0;
}
