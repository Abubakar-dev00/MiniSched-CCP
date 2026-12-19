/*
 * MiniSched - CCP, Operating Systems, Lahore Garrison University
 * Group: Abubakar Imran (067), Arham (079), Hassan (066)
 * Instructor: Sir Haroon
 */
/*
 * bbuf.h - bounded buffer (producer-consumer), Part D2.
 *
 * Two implementations behind one interface:
 *   BB_SEM : counting semaphores `empty` and `full` plus a mutex (required)
 *   BB_CV  : one mutex plus two condition variables (bonus)
 */
#ifndef MS_BBUF_H
#define MS_BBUF_H

#include <pthread.h>
#include <semaphore.h>

enum bb_mode { BB_SEM = 0, BB_CV = 1 };

struct bbuf {
    void          **slots;
    int             size;
    int             in, out, count;
    int             mode;
    int             swapped;      /* demo only: wrong wait() order       */
    sem_t           empty;        /* free slots                          */
    sem_t           full;         /* filled slots                        */
    pthread_mutex_t m;
    pthread_cond_t  not_full, not_empty;
    long            prod_blocked; /* times producer had to wait (atomic) */
    long            cons_blocked; /* times consumer had to wait (atomic) */
};

int   bbuf_init(struct bbuf *b, int size, int mode);
void  bbuf_put(struct bbuf *b, void *item);
void *bbuf_get(struct bbuf *b);
void  bbuf_destroy(struct bbuf *b);

#endif
