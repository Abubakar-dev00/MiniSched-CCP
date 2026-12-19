#!/usr/bin/env bash
# MiniSched - CCP, Operating Systems, Lahore Garrison University
# Group: Abubakar Imran (067), Arham (079), Hassan (066)   Instructor: Sir Haroon
# D3: readers-writers. The scheduler writes the shared stats table, two
# monitor processes read it at the same time (process-shared rwlock).
# Part 1: normal readers (short read sections) - everything progresses.
# Part 2: readers hold the lock for 300 ms in overlapping turns. With the
#         default reader-preference lock the writer starves; with
#         --writer-pref (bonus fix) its wait is bounded.
cd "$(dirname "$0")/.." || exit 1
mkdir -p tests/out
run() {   # $1 = extra minisched flag, $2 = hold ms, $3 = tag
    ./minisched --policy rr --cpus 2 --tick-ms 10 --no-fifo --quiet $1 workloads/mixed.wl \
        > tests/out/rw_$3_sched.out 2>&1 &
    local MS=$!
    sleep 0.2
    ./monitor -q -i 0 -H $2 -n 12 > tests/out/rw_$3_m1.out 2>&1 &
    local M1=$!
    sleep 0.15
    ./monitor -q -i 0 -H $2 -n 12 > tests/out/rw_$3_m2.out 2>&1 &
    local M2=$!
    wait $M1 $M2 $MS
    echo "[$3] $(grep 'shared table' tests/out/rw_$3_sched.out)"
    echo "[$3] makespan: $(grep -o 'makespan=[0-9.]*' tests/out/rw_$3_sched.out)"
    tail -1 tests/out/rw_$3_m1.out; tail -1 tests/out/rw_$3_m2.out
}
echo "=== Part 1: two monitors, short reads ==="
run "" 1 short
head -3 tests/out/rw_short_m1.out
echo
echo "=== Part 2: overlapping long reads, reader-preference lock (writer starves) ==="
run "" 300 readerpref
echo
echo "=== Part 3: same readers, --writer-pref (fix) ==="
run "--writer-pref" 300 writerpref
