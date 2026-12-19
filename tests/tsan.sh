#!/usr/bin/env bash
# MiniSched - CCP, Operating Systems, Lahore Garrison University
# Group: Abubakar Imran (067), Arham (079), Hassan (066)   Instructor: Sir Haroon
# D5: build everything with -fsanitize=thread and run the threaded parts.
# Any data race makes TSan print "WARNING: ThreadSanitizer" and exit 66.
cd "$(dirname "$0")/.." || exit 1
B=build-tsan; mkdir -p $B tests/out
F="-std=c11 -O1 -g -Wall -Wextra -D_GNU_SOURCE -pthread -fsanitize=thread"
L="-pthread -lrt -lm -fsanitize=thread"
set -e
gcc $F -o $B/minisched src/minisched.c src/policies.c src/bbuf.c src/parstats.c $L
gcc $F -o $B/jobproc src/jobproc.c $L
gcc $F -o $B/monitor src/monitor.c $L
gcc $F -o $B/submit src/submit.c $L
gcc $F -o $B/racelab src/racelab.c $L
gcc $F -o $B/bbtest src/bbtest.c src/bbuf.c $L
gcc $F -o $B/dining src/dining.c $L
set +e
export TSAN_OPTIONS="halt_on_error=0 exitcode=66"
rc=0
t() { echo "--- $*"; "$@" > tests/out/tsan_last.out 2>&1; local r=$?
      if grep -q "ThreadSanitizer" tests/out/tsan_last.out; then echo "RACE REPORTED:"; grep -A5 "WARNING" tests/out/tsan_last.out | head -20; rc=1;
      elif [ $r -ne 0 ]; then echo "exit $r"; tail -5 tests/out/tsan_last.out; rc=1; else echo "    no races reported"; fi; }
t $B/minisched --policy rr   --cpus 4 --tick-us 500 --jobproc $B/jobproc --no-fifo --quiet workloads/many_short.wl
t $B/minisched --policy srtf --cpus 4 --tick-us 500 --jobproc $B/jobproc --no-fifo --quiet workloads/mixed.wl
t $B/minisched --policy prio --cpus 3 --tick-us 500 --jobproc $B/jobproc --no-fifo --quiet --cs-cost 1 workloads/mixed.wl
( sleep 0.3; $B/submit T1 2 0 >/dev/null; $B/submit T2 3 1 >/dev/null ) &
t $B/minisched --policy rr --cpus 4 --tick-us 1000 --jobproc $B/jobproc --linger 1 --quiet --buf 1 workloads/many_short.wl
t $B/racelab --mutex  -t 4 -n 200000
t $B/racelab --atomic -t 4 -n 200000
t $B/bbtest -s 1 -n 300 -c 100
t $B/bbtest -s 8 -n 300 -p 100 --cv
t $B/dining --order -s 2
t $B/dining --limit -s 2
echo "--- (expected) unsafe counter IS a race - TSan must catch it:"
$B/racelab --unsafe -t 4 -n 10000 > tests/out/tsan_unsafe.out 2>&1
grep -q "data race" tests/out/tsan_unsafe.out && echo "    TSan reports the data race in --unsafe mode (as intended)"
[ $rc = 0 ] && echo "TSAN PASS: no data races in the protected code" || echo "TSAN FAIL"
exit $rc
