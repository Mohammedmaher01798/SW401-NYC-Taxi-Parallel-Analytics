"""Phase 2 (Member B) plots from the summary CSVs written by scripts/phase2/run_member_b.sh.

Usage (repo root):  python3 scripts/phase2/plot_member_b.py [results_dir] [plots_dir]
Defaults: results/phase2  ->  plots/
Writes: ping_pong_graph.png, overlap_app_graph.png, overlap_benchmark_graph.png
Only plots values that are in the CSVs; nothing is fitted or extrapolated.
"""
import csv
import os
import sys

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

RES = sys.argv[1] if len(sys.argv) > 1 else "results/phase2"
OUT = sys.argv[2] if len(sys.argv) > 2 else "plots"
os.makedirs(OUT, exist_ok=True)

BLUE, ORANGE, AQUA, YELLOW = "#257de0", "#f47230", "#00b894", "#f2a600"
TEXT, MUTED, GRID = "#191919", "#666666", "#e4e4e4"

plt.rcParams.update({
    "font.size": 10, "axes.edgecolor": MUTED, "axes.labelcolor": TEXT, "xtick.color": MUTED,
    "ytick.color": MUTED, "axes.grid": True, "grid.color": GRID, "grid.linewidth": 0.8,
    "axes.spines.top": False, "axes.spines.right": False, "lines.linewidth": 2, "lines.markersize": 6,
    "legend.frameon": False,
})


def read(name):
    path = os.path.join(RES, name)
    if not os.path.exists(path):
        print(f"skip: {path} not found")
        return None
    with open(path, newline="") as f:
        rows = [r for r in csv.DictReader(f) if all(v not in (None, "") for v in r.values())]
    return rows or None


def save(fig, name):
    fig.tight_layout()
    p = os.path.join(OUT, name)
    fig.savefig(p, dpi=200)
    plt.close(fig)
    print("wrote", p)


# ---- 1. ping-pong: latency (one-way time) and bandwidth vs message size ----
rows = read("pingpong_summary.csv")
if rows:
    n = [int(r["bytes"]) for r in rows]
    one_way = [float(r["one_way_us"]) for r in rows]
    bw = [float(r["bandwidth_MBps"]) for r in rows]
    fig, (a, b) = plt.subplots(1, 2, figsize=(11, 4.2))
    a.loglog(n, one_way, "o-", color=BLUE, base=2)
    a.set_yscale("log", base=10)
    a.set_title("One-way time vs message size (median of runs)", color=TEXT)
    a.set_xlabel("Message size (bytes)")
    a.set_ylabel("One-way time (µs) = RTT / 2")
    b.semilogx(n, bw, "o-", color=BLUE, base=2)
    b.set_title("Achieved bandwidth vs message size", color=TEXT)
    b.set_xlabel("Message size (bytes)")
    b.set_ylabel("Bandwidth (MB/s)")
    for ax in (a, b):   # mark the size of the application's reduction message (6384 bins x 6 doubles)
        ax.axvline(306432, color=MUTED, linestyle="--", linewidth=1)
    a.annotate("tree-reduce message\n306,432 B", xy=(306432, min(one_way)), xytext=(-6, 4),
               textcoords="offset points", ha="right", va="bottom", color=MUTED, fontsize=8)
    save(fig, "ping_pong_graph.png")

# ---- 2. overlap on the application's tree reduction ----
rows = read("overlap_app_summary.csv")
if rows:
    ci = [int(r["comp_iters"]) for r in rows]
    series = [("comm_only_us", "communication only", MUTED, ":"),
              ("comp_only_us", "computation only", YELLOW, ":"),
              ("blocking_us", "blocking (comm then comp)", ORANGE, "-"),
              ("nonblocking_us", "non-blocking (overlapped)", BLUE, "-")]
    procs = rows[0]["procs"]
    fig, (a, b) = plt.subplots(1, 2, figsize=(11, 4.2))
    for key, label, color, ls in series:
        a.plot(ci, [float(r[key]) for r in rows], marker="o", linestyle=ls, color=color, label=label)
    a.set_title(f"Tree reduction + independent work ({procs} ranks)", color=TEXT)
    a.set_xlabel("Computation per tree step (comp_iters)")
    a.set_ylabel("Time per reduction (µs, median)")
    a.legend(fontsize=8)
    b.plot(ci, [float(r["saved_pct"]) for r in rows], "o-", color=BLUE)
    b.axhline(0, color=MUTED, linewidth=1)
    b.set_title("Time saved by non-blocking vs blocking", color=TEXT)
    b.set_xlabel("Computation per tree step (comp_iters)")
    b.set_ylabel("Saved (%)")
    save(fig, "overlap_app_graph.png")

# ---- 3. overlap micro-benchmark (10 MB message, 2 ranks) ----
rows = read("overlap_bench_summary.csv")
if rows:
    ci = [int(r["comp_iters"]) for r in rows]
    fig, (a, b) = plt.subplots(1, 2, figsize=(11, 4.2))
    a.plot(ci, [float(r["blocking_s"]) * 1e3 for r in rows], "o-", color=ORANGE, label="blocking")
    a.plot(ci, [float(r["nonblocking_s"]) * 1e3 for r in rows], "o-", color=BLUE, label="non-blocking")
    a.set_title("10 MB message, 2 ranks (median of 10)", color=TEXT)
    a.set_xlabel("Computation (comp_iters)")
    a.set_ylabel("Time (ms)")
    a.legend(fontsize=8)
    b.plot(ci, [float(r["saved_pct"]) for r in rows], "o-", color=BLUE)
    b.axhline(0, color=MUTED, linewidth=1)
    b.set_title("Time saved by non-blocking vs blocking", color=TEXT)
    b.set_xlabel("Computation (comp_iters)")
    b.set_ylabel("Saved (%)")
    save(fig, "overlap_benchmark_graph.png")
