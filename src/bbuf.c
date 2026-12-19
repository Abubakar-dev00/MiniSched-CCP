/*
 * MiniSched - CCP, Operating Systems, Lahore Garrison University
 * Group: Abubakar Imran (067), Arham (079), Hassan (066)
 * Instructor: Sir Haroon
 */
/*
 * bbuf.c - bounded buffer, Part D2.
 *
 * Semaphore version (classic solution):
 *   producer: wait(empty); lock(m); insert; unlock(m); post(full)
 *   consumer: wait(full);  lock(m); remove; unlock(m); post(empty)
 *
 * Why the order of the two waits matters: if the producer did
 * lock(m) BEFORE wait(empty) and the buffer is full, it sleeps on `empty`
 * while holding m. The consumer then blocks on lock(m) and can never post
 * `empty`, so both wait forever (deadlock). `swapped` reproduces this.
 */
#include "bbuf.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>

static void sem_wait_counted(sem_t *s, long *blocked)
{
    if (sem_trywait(s) == 0)
        return;
    __atomic_fetch_add(blocked, 1, __ATOMIC_RELAXED);
    while (sem_wait(s) < 0) {
        if (errno != EINTR) {
            perror("sem_wait");
            abort();
        }
    }
}

int bbuf_init(struct bbuf *b, int size, int mode)
{
    if (size < 1)
        return -1;
    b->slots = calloc((size_t)size, sizeof(void *));
    if (!b->slots)
        return -1;
    b->size = size;
    b->in = b->out = b->count = 0;
    b->mode = mode;
    b->swapped = 0;
    b->prod_blocked = b->cons_blocked = 0;
    if (pthread_mutex_init(&b->m, NULL) != 0)
        return -1;
    if (mode == BB_SEM) {
        if (sem_init(&b->empty, 0, (unsigned)size) < 0 || sem_init(&b->full, 0, 0) < 0)
            return -1;
    } else {
        if (pthread_cond_init(&b->not_full, NULL) != 0 ||
            pthread_cond_init(&b->not_empty, NULL) != 0)
            return -1;
    }
    return 0;
}

void bbuf_put(struct bbuf *b, void *item)
{
    if (b->mode == BB_SEM) {
        if (b->swapped) {                     /* WRONG order: demo only */
            pthread_mutex_lock(&b->m);
            sem_wait_counted(&b->empty, &b->prod_blocked);
        } else {
            sem_wait_counted(&b->empty, &b->prod_blocked);
            pthread_mutex_lock(&b->m);
        }
        b->slots[b->in] = item;
        b->in = (b->in + 1) % b->size;
        b->count++;
        pthread_mutex_unlock(&b->m);
        sem_post(&b->full);
    } else {
        pthread_mutex_lock(&b->m);
        if (b->count == b->size)
            b->prod_blocked++;
        while (b->count == b->size)
            pthread_cond_wait(&b->not_full, &b->m);
        b->slots[b->in] = item;
        b->in = (b->in + 1) % b->size;
        b->count++;
        pthread_cond_signal(&b->not_empty);
        pthread_mutex_unlock(&b->m);
    }
}

void *bbuf_get(struct bbuf *b)
{
    void *item;
    if (b->mode == BB_SEM) {
        sem_wait_counted(&b->full, &b->cons_blocked);
        pthread_mutex_lock(&b->m);
        item = b->slots[b->out];
        b->out = (b->out + 1) % b->size;
        b->count--;
        pthread_mutex_unlock(&b->m);
        sem_post(&b->empty);
    } else {
        pthread_mutex_lock(&b->m);
        if (b->count == 0)
            b->cons_blocked++;
        while (b->count == 0)
            pthread_cond_wait(&b->not_empty, &b->m);
        item = b->slots[b->out];
        b->out = (b->out + 1) % b->size;
        b->count--;
        pthread_cond_signal(&b->not_full);
        pthread_mutex_unlock(&b->m);
    }
    return item;
}

void bbuf_destroy(struct bbuf *b)
{
    if (b->mode == BB_SEM) {
        sem_destroy(&b->empty);
        sem_destroy(&b->full);
    } else {
        pthread_cond_destroy(&b->not_full);
        pthread_cond_destroy(&b->not_empty);
    }
    pthread_mutex_destroy(&b->m);
    free(b->slots);
    b->slots = NULL;
}
