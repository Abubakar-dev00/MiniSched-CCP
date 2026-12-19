# MiniSched workload - CCP, Operating Systems, LGU (Abubakar Imran 067, Arham 079, Hassan 066)
# Edge cases: simultaneous arrivals, one-tick job, non-zero exit, killed by signal
A1 0 5 2
A2 0 5 2
A3 0 5 2
ONE 1 1 0
BAD 2 4 1 exit=3
KILL 3 6 1 sig=9
LATE 30 2 1
