#!/usr/bin/env python3
# MiniSched - CCP, Operating Systems, Lahore Garrison University
# Group: Abubakar Imran (067), Arham (079), Hassan (066)   Instructor: Sir Haroon
"""Runs every experiment needed for the analysis report and stores the
measured numbers in docs/data/results.json (+ charts in docs/data/*.png).
Usage (from the project root, after `make`):  python3 tests/experiments.py
"""
import json, os, re, subprocess

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(ROOT)
OUT = "docs/data"
os.makedirs(OUT, exist_ok=True)
POL = ["fcfs", "sjf", "srtf", "prio", "rr"]


def sh(cmd, timeout=120):
    p = subprocess.run(cmd, shell=True, capture_output=True, text=True, timeout=timeout)
    return p.stdout + p.stderr, p.returncode


def parse(out):
    jobs = {}
    for line in out.splitlines():
        f = line.split()
        if len(f) >= 11 and re.match(r"^-?\d+\.\d\d$", f[1] or "") and f[4] != "-":
            jobs[f[0]] = dict(arr=float(f[1]), burst=float(f[2]), prio=int(f[3]),
                              first=float(f[4]), compl=float(f[5]), tat=float(f[6]),
                              wait=float(f[7]), resp=float(f[8]))
    m = re.search(r"AVERAGE\s+TAT=([\d.]+)\s+WAIT=([\d.]+)\s+RESP=([\d.]+)", out)
    s = re.search(r"makespan=([\d.]+).*utilization=([\d.]+)%.*throughput=([\d.]+).*context switches=(\d+)", out)
    return dict(jobs=jobs, tat=float(m.group(1)), wait=float(m.group(2)), resp=float(m.group(3)),
                makespan=float(s.group(1)), util=float(s.group(2)), thr=float(s.group(3)),
                cs=int(s.group(4)))


def det(policy, wl, extra=""):
    out, rc = sh(f"./minisched --det --no-fifo --quiet --policy {policy} {extra} workloads/{wl}.wl")
    assert rc == 0, out
    return parse(out)


R = {}
# 1. policy comparison, deterministic (repeatable)
R["policies"] = {}
for wl in ["cpu_heavy", "mixed", "many_short"]:
    R["policies"][wl] = {}
    for p in POL:
        r = det(p, wl, "--quantum 4 --aging 5")
        short = [j for k, j in r["jobs"].items() if j["burst"] <= 5]
        r["short_wait"] = sum(j["wait"] for j in short) / len(short) if short else None
        r["short_resp"] = sum(j["resp"] for j in short) / len(short) if short else None
        r.pop("jobs")
        R["policies"][wl][p] = r

# 1b. real-time, 2 vCPUs (one run each)
R["policies_rt"] = {}
for p in POL:
    out, _ = sh(f"./minisched --no-fifo --quiet --cpus 2 --tick-ms 5 --policy {p} workloads/mixed.wl")
    r = parse(out); r.pop("jobs"); R["policies_rt"][p] = r

# 2. convoy effect: FCFS vs SJF on V1 + mixed short jobs
R["convoy"] = {p: det(p, "v1_fcfs")["wait"] for p in ["fcfs", "sjf", "rr"]}
R["convoy"]["fcfs_reordered"] = det("fcfs", "v2_fcfs")["wait"]

# 3. starvation: priority with/without aging
R["starvation"] = {}
for a in [0, 1, 2, 5, 10]:
    r = det("prio", "starvation", f"--aging {a}")
    R["starvation"][a] = dict(low_wait=r["jobs"]["LOW"]["wait"], low_resp=r["jobs"]["LOW"]["resp"],
                              avg_wait=r["wait"], cs=r["cs"])

# 4. RR quantum sweep
R["quantum"] = {}
for wl in ["mixed", "many_short", "cpu_heavy"]:
    R["quantum"][wl] = {}
    for q in [1, 2, 4, 8, 16]:
        r0 = det("rr", wl, f"--quantum {q}")
        r1 = det("rr", wl, f"--quantum {q} --cs-cost 1")
        R["quantum"][wl][q] = dict(wait=r0["wait"], resp=r0["resp"], tat=r0["tat"], cs=r0["cs"],
                                   wait_cs1=r1["wait"], util_cs1=r1["util"])

# 5. vCPUs (real-time) on cpu_heavy
R["cpus"] = {}
for n in [1, 2, 4]:
    out, _ = sh(f"./minisched --no-fifo --quiet --cpus {n} --tick-ms 5 --policy rr workloads/cpu_heavy.wl")
    r = parse(out); r.pop("jobs"); R["cpus"][n] = r

# 6. B4 parallel statistics
out, _ = sh("./parstats 1000000 20")
rows = re.findall(r"^(\d)\s+([\d.]+)\s+([\d.]+)\s+([\d.]+)\s+([\d.]+)\s+(\S+)$", out, re.M)
R["parstats"] = dict(raw=out, rows=[dict(p=int(a), total=float(b), par=float(c), sp=float(d),
                                         amdahl=float(e), kf=f) for a, b, c, d, e, f in rows],
                     s_meas=float(re.search(r"S_meas = ([\d.]+)", out).group(1)))
R["nproc"] = int(sh("nproc")[0].strip())

# 7. D1 race lab (3 repetitions)
R["race"] = []
for _ in range(3):
    out, _ = sh("./racelab --all -t 4 -n 1000000")
    for m in re.findall(r"^(unsafe|mutex|atomic)\s+(\d+)\s+(-?\d+)\s+([\d.]+)", out, re.M):
        R["race"].append(dict(mode=m[0], total=int(m[1]), lost=int(m[2]), time=float(m[3])))

# 8. D2 bounded buffer
R["bbuf"] = []
for impl in ["", "--cv"]:
    for size in [1, 8]:
        for name, args in [("fast producer / slow consumer", "-p 0 -c 500"),
                           ("slow producer / fast consumer", "-p 500 -c 0"),
                           ("equal speed (both 500 us)", "-p 500 -c 500")]:
            out, _ = sh(f"./bbtest -s {size} -n 400 {args} {impl}")
            m = re.search(r"time=([\d.]+)s\s+producer-blocked=(\d+)\s+consumer-blocked=(\d+)", out)
            R["bbuf"].append(dict(impl="cv" if impl else "sem", size=size, case=name,
                                  time=float(m.group(1)), pb=int(m.group(2)), cb=int(m.group(3))))
out, rc = sh("timeout 20 ./bbtest -s 2 -n 100 -c 1000 --swap")
R["bbuf_swap"] = dict(rc=rc, out=out.strip())

# 9. D3 readers-writers
out, _ = sh("./tests/rw_test.sh", timeout=200)
R["rw"] = out

# 10. D4 dining
R["dining"] = {}
for s in ["naive", "order", "limit"]:
    out, rc = sh(f"timeout 20 ./dining --{s} -s 5")
    R["dining"][s] = dict(rc=rc, out=out.strip())

json.dump(R, open(f"{OUT}/results.json", "w"), indent=1)

# ---------------- charts ----------------
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

plt.rcParams.update({"font.size": 9, "axes.spines.top": False, "axes.spines.right": False})
C = ["#2a6f97", "#e07a5f", "#3d405b", "#81b29a", "#f2cc8f"]

fig, axs = plt.subplots(1, 3, figsize=(9.5, 2.8))
for ax, (metric, title) in zip(axs, [("wait", "Average waiting (ticks)"),
                                     ("resp", "Average response (ticks)"),
                                     ("cs", "Context switches")]):
    x = range(len(POL)); w = 0.38
    for i, wl in enumerate(["cpu_heavy", "mixed"]):
        ax.bar([k + (i - 0.5) * w for k in x], [R["policies"][wl][p][metric] for p in POL], w,
               label=wl.replace("_", "-"), color=C[i])
    ax.set_xticks(list(x)); ax.set_xticklabels([p.upper() for p in POL]); ax.set_title(title)
axs[0].legend(frameon=False)
fig.tight_layout(); fig.savefig(f"{OUT}/policies.png", dpi=160); plt.close(fig)

fig, axs = plt.subplots(1, 3, figsize=(9.5, 2.8))
qs = [1, 2, 4, 8, 16]
for ax, (metric, title) in zip(axs, [("wait", "Avg waiting (ticks)"), ("resp", "Avg response (ticks)"),
                                     ("cs", "Context switches")]):
    for i, wl in enumerate(["mixed", "many_short", "cpu_heavy"]):
        ax.plot(qs, [R["quantum"][wl][q][metric] for q in qs], marker="o", color=C[i],
                label=wl.replace("_", "-"))
    ax.set_xscale("log", base=2); ax.set_xticks(qs); ax.set_xticklabels(qs)
    ax.set_xlabel("quantum (ticks)"); ax.set_title(title)
axs[2].set_yscale("log")
axs[0].legend(frameon=False)
fig.tight_layout(); fig.savefig(f"{OUT}/quantum.png", dpi=160); plt.close(fig)

fig, ax = plt.subplots(figsize=(4.2, 2.8))
ps = [r["p"] for r in R["parstats"]["rows"]]
ax.plot(ps, [r["sp"] for r in R["parstats"]["rows"]], marker="o", color=C[0], label="measured")
ax.plot(ps, [r["amdahl"] for r in R["parstats"]["rows"]], marker="s", ls="--", color=C[1],
        label=f"Amdahl (S={R['parstats']['s_meas']:.2f})")
ax.plot(ps, ps, color="#bbbbbb", ls=":", label="ideal")
ax.set_xticks(ps); ax.set_xlabel("threads"); ax.set_ylabel("speedup"); ax.legend(frameon=False)
ax.set_title(f"B4 speedup ({R['nproc']}-core machine)")
fig.tight_layout(); fig.savefig(f"{OUT}/speedup.png", dpi=160); plt.close(fig)
print("done ->", OUT)
