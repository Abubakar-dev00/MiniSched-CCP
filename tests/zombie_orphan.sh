#!/usr/bin/env bash
# MiniSched - CCP, Operating Systems, Lahore Garrison University
# Group: Abubakar Imran (067), Arham (079), Hassan (066)   Instructor: Sir Haroon
# A5: (i) zombie: delay waitpid, show <defunct> with ps, show it disappears after reaping
#     (ii) orphan: kill -9 minisched and show that every jobproc exits (EOF on control pipe)
cd "$(dirname "$0")/.." || exit 1
rc=0
echo "=== (i) Zombie test ==="
./minisched --det --no-fifo --policy fcfs --delay-reap 4 workloads/v1_fcfs.wl > /tmp/ms_zombie.out 2>&1 &
MS=$!
sleep 1.5
echo "--- ps while minisched delays waitpid (STAT Z = zombie) ---"
ps -o pid,ppid,stat,cmd --ppid $MS
Z=$(ps -o stat= --ppid $MS | grep -c Z)
echo "zombies now: $Z"
[ "$Z" -ge 1 ] || { echo "FAIL: expected zombies"; rc=1; }
wait $MS
echo "--- after the fix (waitpid called) ---"
grep "zombie demo" /tmp/ms_zombie.out
Z2=$(ps -eo stat,cmd | grep -v grep | grep -c "jobproc.*Z\|Z.*jobproc\|\[jobproc\] <defunct>")
echo "jobproc zombies left: $Z2"
[ "$Z2" -eq 0 ] || rc=1

echo
echo "=== (ii) Orphan test: kill -9 minisched in the middle of a run ==="
./minisched --policy rr --cpus 2 --tick-ms 20 --no-fifo workloads/cpu_heavy.wl > /dev/null 2>&1 &
MS=$!
sleep 1
echo "--- before kill: jobproc children of $MS ---"
ps -o pid,ppid,stat,cmd --ppid $MS
N=$(pgrep -c -P $MS jobproc)
echo "jobproc processes: $N"
kill -9 $MS
wait $MS 2>/dev/null
sleep 1
echo "--- 1 s after kill -9 ---"
ps -o pid,ppid,stat,cmd -C jobproc || echo "(no jobproc processes at all)"
# Count only LIVE jobprocs. An exited orphan is adopted by init (PPID 1) and
# reaped by it; in a container whose PID 1 does not reap, it may still show
# as Z (<defunct>) - it has exited, it is not running.
LEFT=$(ps -o stat= -C jobproc | grep -vc Z)
echo "live jobproc processes left: $LEFT"
if [ "$N" -ge 1 ] && [ "$LEFT" -eq 0 ]; then
    echo "PASS: no orphans - each jobproc saw EOF on its control pipe and exited"
else
    echo "FAIL"; rc=1
fi
rm -f /tmp/ms_cmd; rm -f /dev/shm/ms_stats
exit $rc
