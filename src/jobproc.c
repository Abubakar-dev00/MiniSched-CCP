/*
 * MiniSched - CCP, Operating Systems, Lahore Garrison University
 * Group: Abubakar Imran (067), Arham (079), Hassan (066)
 * Instructor: Sir Haroon
 */
/*
 * jobproc.c - one child process per job (Part A1/A2).
 *
 * usage: jobproc <label> <burst> <tick_us> [exit_code] [signal]
 *
 * stdin  = read end of the CONTROL pipe (minisched -> jobproc)
 * stdout = write end of the REPLY pipe  (jobproc -> minisched)
 *
 * Protocol (one text line per message):
 *   minisched : "RUN <ticks>"
 *   jobproc   : "USED <n> REMAINING <m>"   or   "DONE"
 *
 * The job only does fake CPU work when told to. If minisched dies, the
 * last write end of the control pipe is closed, read() returns 0 (EOF)
 * and jobproc exits, so no orphan is left behind.
 *
 * Optional test hooks: exit_code makes the job exit with that status after
 * finishing its burst; signal makes the job kill itself with that signal
 * half way through its burst (used to test "job killed by a signal").
 */
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static ssize_t read_line(int fd, char *buf, size_t cap)
{
    size_t n = 0;
    while (n + 1 < cap) {
        char c;
        ssize_t r = read(fd, &c, 1);
        if (r == 0)
            return n == 0 ? 0 : (ssize_t)n;   /* EOF */
        if (r < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (c == '\n')
            break;
        buf[n++] = c;
    }
    buf[n] = '\0';
    return (ssize_t)n + 1;
}

static int write_all(int fd, const char *s, size_t len)
{
    while (len > 0) {
        ssize_t w = write(fd, s, len);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        s += w;
        len -= (size_t)w;
    }
    return 0;
}

/* One tick of fake CPU work: sleep for tick_us (real-time mode) or do
 * nothing at all (deterministic mode, tick_us == 0). */
static void one_tick(long tick_us)
{
    if (tick_us <= 0)
        return;
    struct timespec ts = { tick_us / 1000000, (tick_us % 1000000) * 1000 };
    while (nanosleep(&ts, &ts) < 0 && errno == EINTR)
        ;
}

int main(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr, "usage: jobproc <label> <burst> <tick_us> [exit_code] [signal]\n");
        return 2;
    }
    const char *label = argv[1];
    long burst   = strtol(argv[2], NULL, 10);
    long tick_us = strtol(argv[3], NULL, 10);
    int  exit_code = argc > 4 ? atoi(argv[4]) : 0;
    int  die_sig   = argc > 5 ? atoi(argv[5]) : 0;
    (void)label;

    /* Shutdown is driven by minisched (EOF on the control pipe), so a
     * Ctrl-C on the terminal's process group must not kill the jobs. */
    signal(SIGINT, SIG_IGN);

    long remaining = burst, used_total = 0;
    char line[64], out[64];

    for (;;) {
        ssize_t r = read_line(STDIN_FILENO, line, sizeof line);
        if (r == 0)          /* EOF: parent is gone -> exit, no orphan */
            return 0;
        if (r < 0) {
            perror("jobproc: read");
            return 1;
        }
        long k;
        if (sscanf(line, "RUN %ld", &k) != 1 || k <= 0) {
            if (write_all(STDOUT_FILENO, "ERR\n", 4) < 0)
                return 1;
            continue;
        }
        if (k > remaining)
            k = remaining;
        for (long i = 0; i < k; i++) {
            one_tick(tick_us);
            used_total++;
            if (die_sig > 0 && used_total * 2 >= burst)
                raise(die_sig);            /* test hook: killed by signal */
        }
        remaining -= k;
        int len;
        if (remaining == 0)
            len = snprintf(out, sizeof out, "DONE\n");
        else
            len = snprintf(out, sizeof out, "USED %ld REMAINING %ld\n", k, remaining);
        if (write_all(STDOUT_FILENO, out, (size_t)len) < 0)
            return 1;                      /* EPIPE: parent gone */
        if (remaining == 0)
            break;
    }
    return exit_code;
}
