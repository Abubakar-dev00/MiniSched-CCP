#!/usr/bin/env bash
# MiniSched - CCP, Operating Systems, Lahore Garrison University
# Group: Abubakar Imran (067), Arham (079), Hassan (066)   Instructor: Sir Haroon
# D5: 1000-job stress test run 20 times (4 vCPUs, real-time mode, 1 ms tick).
# Every run must finish (no deadlock, 60 s timeout) and finished == submitted.
cd "$(dirname "$0")/.." || exit 1
mkdir -p tests/out
RUNS=${RUNS:-20}; fail=0
pols=(fcfs sjf srtf prio rr)
for i in $(seq 1 $RUNS); do
    p=${pols[$(( (i-1) % 5 ))]}
    out=tests/out/stress_$i.out
    timeout 60 ./minisched --policy $p --cpus 4 --tick-us 1000 --no-fifo --quiet \
        workloads/stress_1000.wl > $out 2>&1
    rc=$?
    fin=$(grep -o 'finished-jobs counter = [0-9]*' $out | grep -o '[0-9]*$')
    tot=$(grep -o 'total jobs = [0-9]*' $out | grep -o '[0-9]*$')
    if [ $rc -eq 0 ] && [ "$fin" = 1000 ] && [ "$tot" = 1000 ] && grep -q -- '-> OK' $out; then
        printf "run %2d  %-5s finished=%s/%s  %s\n" $i $p "$fin" "$tot" "$(grep -o 'makespan=[0-9.]*' $out)"
    else
        printf "run %2d  %-5s FAILED (rc=%s finished=%s)\n" $i $p $rc "$fin"; fail=1
    fi
done
[ $fail = 0 ] && echo "STRESS PASS: $RUNS x 1000 jobs, no deadlock, finished == submitted" || echo "STRESS FAIL"
exit $fail
