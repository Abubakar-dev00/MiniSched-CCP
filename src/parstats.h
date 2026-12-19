/*
 * MiniSched - CCP, Operating Systems, Lahore Garrison University
 * Group: Abubakar Imran (067), Arham (079), Hassan (066)
 * Instructor: Sir Haroon
 */
/* parstats.h - parallel statistics and Amdahl's Law (Part B4). */
#ifndef MS_PARSTATS_H
#define MS_PARSTATS_H

/* Generates n waiting-time samples (exponential, given mean), computes
 * sum/avg/min/max/stddev with 1, 2 and 4 threads (fork-join with pthreads),
 * `reps` times each, and prints a speedup / Amdahl table. Returns 0 on
 * success. */
int parstats_run(long n, int reps, double mean);

#endif
