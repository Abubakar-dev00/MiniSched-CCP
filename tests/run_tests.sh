#!/usr/bin/env bash
# MiniSched - CCP, Operating Systems, Lahore Garrison University
# Group: Abubakar Imran (067), Arham (079), Hassan (066)   Instructor: Sir Haroon
# make test: mandatory validation tests V1-V6 + edge cases + IPC/sync checks.
cd "$(dirname "$0")/.." || exit 1
mkdir -p tests/out
PASS=0; FAIL=0
ok()   { echo "  PASS  $1"; PASS=$((PASS+1)); }
bad()  { echo "  FAIL  $1"; FAIL=$((FAIL+1)); }

# col <file> <label> <column>: Job Arr Burst Prio First Compl TAT Wait Resp CPU Status
col() { awk -v l="$2" -v c="$3" '$1==l && NF>=11 {print $c; exit}' "$1"; }
avg() { grep -o "$2=[0-9.]*" "$1" | head -1 | cut -d= -f2; }

# check <name> <outfile> <column> "P1=v P2=v ..."
check() {
    local name=$1 f=$2 c=$3 exp=$4 good=1 got=""
    for kv in $exp; do
        local lab=${kv%%=*} want=${kv#*=}
        local v; v=$(col "$f" "$lab" "$c")
        got="$got $lab=$v"
        awk -v a="$v" -v b="$want" 'BEGIN{exit !(a!="" && (a-b)<0.005 && (b-a)<0.005)}' || good=0
    done
    if [ $good = 1 ]; then ok "$name:$got"; else bad "$name: expected [$exp] got [$got]"; fi
}
checkavg() {
    local v; v=$(avg "$2" "$3")
    if awk -v a="$v" -v b="$4" 'BEGIN{exit !(a!="" && (a-b)<0.005 && (b-a)<0.005)}'; then
        ok "$1: average $3=$v"; else bad "$1: average $3 expected $4 got $v"; fi
}
run() { ./minisched --det --no-fifo "$@" > "tests/out/$(basename "${@: -1}" .wl).out" 2>&1; }

echo "== Mandatory validation tests (deterministic mode) =="
run --policy fcfs workloads/v1_fcfs.wl
check V1 tests/out/v1_fcfs.out 8 "P1=0 P2=24 P3=27";            checkavg V1 tests/out/v1_fcfs.out WAIT 17
run --policy fcfs workloads/v2_fcfs.wl
check V2 tests/out/v2_fcfs.out 8 "P1=6 P2=0 P3=3";              checkavg V2 tests/out/v2_fcfs.out WAIT 3
run --policy srtf workloads/v3_srtf.wl
check V3 tests/out/v3_srtf.out 8 "P1=7 P2=0 P3=1"
run --policy srtf workloads/v4_srtf.wl
check V4-completion tests/out/v4_srtf.out 6 "P1=13 P2=5 P3=22"
check V4-waiting    tests/out/v4_srtf.out 8 "P1=4 P2=0 P3=11"
run --policy rr --quantum 4 workloads/v5_rr.wl
check V5-turnaround tests/out/v5_rr.out 7 "P1=17 P2=22 P3=9 P4=9 P5=20 P6=15"
check V5-waiting    tests/out/v5_rr.out 8 "P1=12 P2=16 P3=6 P4=8 P5=15 P6=11"
run --policy rr --quantum 4 workloads/v6_rr.wl
check V6 tests/out/v6_rr.out 8 "P1=6 P2=4 P3=7";                checkavg V6 tests/out/v6_rr.out WAIT 5.67

echo "== Edge cases =="
run --policy fcfs workloads/edge.wl
f=tests/out/edge.out
check simultaneous-arrivals-FCFS-order $f 5 "A1=0 A2=5 A3=10"
check one-tick-job $f 7 "ONE=15"
grep -q "^BAD .*exit 3" $f && ok "job exits with non-zero status (exit 3 reported)" || bad "non-zero exit"
grep -q "^KILL .*killed(sig 9)" $f && ok "job killed by a signal (SIGKILL reported)" || bad "killed job"
grep -q "idle 20-30" $f && ok "idle CPU shown in Gantt chart when no job is ready" || bad "idle gap"
./minisched --det --no-fifo --jobproc ./no_such_binary workloads/v6_rr.wl > tests/out/execfail.out 2>&1
[ $? = 0 ] && grep -q "exit 127 (failed)" tests/out/execfail.out && ok "failed exec reported, server did not crash" || bad "exec failure"
./minisched --det --no-fifo --policy rr --quantum 4 --cs-cost 1 workloads/v6_rr.wl > tests/out/cs.out 2>&1
grep -q "|P1 0-4|CS 4-5|P2 5-8|" tests/out/cs.out && grep -q "utilization=90.9%" tests/out/cs.out \
  && ok "context-switch cost appears in Gantt chart and utilization" || bad "cs cost"

echo "== Other policies sanity =="
run --policy sjf workloads/v1_fcfs.wl
check SJF-ties-FCFS tests/out/v1_fcfs.out 8 "P2=0 P3=3 P1=6"
./minisched --det --no-fifo --policy prio --aging 0 workloads/starvation.wl > tests/out/prio0.out 2>&1
./minisched --det --no-fifo --policy prio --aging 2 workloads/starvation.wl > tests/out/prio2.out 2>&1
w0=$(col tests/out/prio0.out LOW 8); w2=$(col tests/out/prio2.out LOW 8)
awk -v a="$w0" -v b="$w2" 'BEGIN{exit !(a>b)}' && ok "aging reduces LOW's waiting ($w0 -> $w2)" || bad "aging"

echo "== Real-time mode, FIFO submit, monitor =="
./minisched --policy rr --cpus 2 --tick-ms 5 --linger 1 workloads/mixed.wl > tests/out/rt.out 2>&1 &
P=$!; sleep 0.3
./monitor -n 1 > tests/out/monitor.out 2>&1
./submit Z1 3 0 > /dev/null; ./submit Z2 2 1 > /dev/null
wait $P
grep -q "MiniSched stats" tests/out/monitor.out && ok "monitor maps shared memory and prints the PCB table" || bad "monitor"
grep -q "submitted via FIFO = 2" tests/out/rt.out && grep -q "^Z2 .*exit 0" tests/out/rt.out \
  && ok "submit -> named pipe -> bounded buffer -> admitted and run" || bad "fifo submit"
grep -q -- "-> OK" tests/out/rt.out && ok "finished counter equals finished jobs (2 vCPUs)" || bad "counter"
[ ! -e /tmp/ms_cmd ] && [ ! -e /dev/shm/ms_stats ] && ok "FIFO unlinked and shm_unlink done at exit" || bad "cleanup"

echo "== Synchronization programs =="
./racelab --all -t 4 -n 1000000 > tests/out/race.out; r=$?
grep -q "^unsafe .* NO" tests/out/race.out && ok "D1 unsafe counter loses updates" || echo "  NOTE  D1 unsafe run happened to be correct this time"
[ $r = 0 ] && ok "D1 mutex and atomic totals correct" || bad "D1"
./bbtest -s 1 -n 200 -c 200 > tests/out/bb.out && ./bbtest -s 8 -n 200 -p 200 --cv >> tests/out/bb.out \
  && ok "D2 bounded buffer (semaphore + condvar) checksums OK" || bad "D2"
timeout 20 ./bbtest -s 2 -n 100 -c 1000 --swap > tests/out/bbswap.out; [ $? = 3 ] && ok "D2 swapped wait() order deadlocks (watchdog)" || bad "D2 swap"
timeout 20 ./dining --naive -s 10 > tests/out/din_naive.out; [ $? = 3 ] && ok "D4 naive version deadlocks (watchdog)" || bad "D4 naive"
./dining --order -s 2 > tests/out/din_order.out && ./dining --limit -s 2 > tests/out/din_limit.out \
  && ok "D4 ordering and semaphore fixes run without deadlock" || bad "D4 fix"

echo
echo "RESULT: $PASS passed, $FAIL failed"
[ $FAIL = 0 ]
