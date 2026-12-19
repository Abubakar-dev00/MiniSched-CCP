/*
 * MiniSched - CCP, Operating Systems, Lahore Garrison University
 * Group: Abubakar Imran (067), Arham (079), Hassan (066)
 * Instructor: Sir Haroon
 */
/*
 * submit.c - send one job to a running minisched through the named pipe
 * /tmp/ms_cmd (Part A4).
 *
 * usage: submit <name> <burst> <priority> [exit=N] [sig=N]
 *
 * The whole line is written with ONE write() smaller than PIPE_BUF, so it
 * is atomic: lines from several concurrent submit clients never interleave.
 */
#include "common.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    if (argc < 4 || argc > 6) {
        fprintf(stderr, "usage: %s <name> <burst> <priority> [exit=N] [sig=N]\n", argv[0]);
        return 2;
    }
    char *e1, *e2;
    long burst = strtol(argv[2], &e1, 10);
    long prio = strtol(argv[3], &e2, 10);
    if (*e1 || *e2 || burst < 1 || prio < 0 || strlen(argv[1]) >= MS_LABEL_LEN ||
        strpbrk(argv[1], " \t\n")) {
        fprintf(stderr, "submit: name must be < %d chars without spaces, burst >= 1, "
                        "priority >= 0\n", MS_LABEL_LEN);
        return 2;
    }
    char line[128];
    int n = snprintf(line, sizeof line, "%s %ld %ld%s%s%s%s\n", argv[1], burst, prio,
                     argc > 4 ? " " : "", argc > 4 ? argv[4] : "", argc > 5 ? " " : "",
                     argc > 5 ? argv[5] : "");
    if (n <= 0 || (size_t)n >= sizeof line || n > PIPE_BUF) {
        fprintf(stderr, "submit: line too long\n");
        return 2;
    }
    /* O_NONBLOCK: fail with ENXIO instead of hanging if nobody reads. */
    int fd = open(MS_FIFO_PATH, O_WRONLY | O_NONBLOCK);
    if (fd < 0) {
        if (errno == ENXIO || errno == ENOENT)
            fprintf(stderr, "submit: minisched is not running (no reader on %s)\n",
                    MS_FIFO_PATH);
        else
            perror("submit: open " MS_FIFO_PATH);
        return 1;
    }
    ssize_t w = write(fd, line, (size_t)n);
    if (w != n) {
        perror("submit: write");
        close(fd);
        return 1;
    }
    if (close(fd) < 0) {
        perror("submit: close");
        return 1;
    }
    printf("submitted: %s", line);
    return 0;
}
