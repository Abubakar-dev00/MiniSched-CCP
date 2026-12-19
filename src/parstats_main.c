/*
 * MiniSched - CCP, Operating Systems, Lahore Garrison University
 * Group: Abubakar Imran (067), Arham (079), Hassan (066)
 * Instructor: Sir Haroon
 */
/* parstats_main.c - stand-alone driver for Part B4.
 * usage: parstats [samples=1000000] [passes=20] [mean=10] */
#include "parstats.h"

#include <stdlib.h>

int main(int argc, char **argv)
{
    long n    = argc > 1 ? atol(argv[1]) : 1000000;
    int  reps = argc > 2 ? atoi(argv[2]) : 20;
    double mean = argc > 3 ? atof(argv[3]) : 10.0;
    return parstats_run(n, reps, mean) == 0 ? 0 : 1;
}
