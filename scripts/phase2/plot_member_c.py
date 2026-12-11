"""Phase 2 (Member C) scaling plots from the CSVs written by scripts/phase2/run_member_c.sh.

Usage (repo root):  python3 scripts/phase2/plot_member_c.py [results_dir] [plots_dir]
Defaults: results/phase2 -> plots/
Writes: strong_scaling_graph.png, weak_scaling_graph.png
Only measured values are plotted; "ideal" lines are computed from the measured 1-process time.
Points with more processes/threads than cores (oversubscribed) are drawn hollow.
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

BLUE, ORANGE = "#257de0", "#f47230"
TEXT, MUTED, GRID = "#191919", "#666666", "#e4e4e4"
plt.rcParams.update({
    "font.size": 10, "axes.edgecolor": MUTED, "axes.labelcolor": TEXT, "xtick.color": MUTED,
    "ytick.color": MUTED, "axes.grid": True, "grid.color": GRID, "grid.linewidth": 0.8,
    "axes.spines.top": False, "axes.spines.right": False, "lines.linewidth": 2, "lines.markersize": 7,
    "legend.frameon": False,
})


def read(name):
    with open(os.path.join(RES, name), newline="") as f:
        return list(csv.DictReader(f))


def series(ax, x, y, over, color, label):
    """line through all points; oversubscribed points hollow"""
    ax.plot(x, y, "-", color=color, label=label)
    for xi, yi, o in zip(x, y, over):
        ax.plot(xi, yi, "o", color=color, markerfacecolor="white" if o else color, markeredgewidth=2)


def save(fig, name):
    fig.tight_layout()
    p = os.path.join(OUT, name)
    fig.savefig(p, dpi=200)
    plt.close(fig)
    print("wrote", p)


cores_note = "hollow = more processes than the 4 cores (oversubscribed)"

# ---- strong scaling ----
s = read("strong_scaling.csv")
P = [int(r["procs"]) for r in s]
T = [float(r["T_median_s"]) for r in s]
over = [r["oversubscribed"] == "yes" for r in s]
omp = read("omp_baseline.csv")
TP = [int(r["threads"]) for r in omp]
TT = [float(r["T_median_s"]) for r in omp]
omp_over = [t > 4 for t in TP]

fig, (a, b) = plt.subplots(1, 2, figsize=(11, 4.4))
series(a, P, [t * 1e3 for t in T], over, BLUE, "MPI (processes)")
series(a, TP, [t * 1e3 for t in TT], omp_over, ORANGE, "OpenMP, Phase 1 (threads)")
a.plot(P, [T[0] / p * 1e3 for p in P], "--", color=MUTED, linewidth=1.2, label="ideal MPI (T1 / p)")
a.set_title("Strong scaling: full file, 23.6 M rows (median of 5)", color=TEXT)
a.set_xlabel("Processes / threads")
a.set_ylabel("Kernel time (ms)")
a.set_xticks(P)
a.legend(fontsize=8)

series(b, P, [T[0] / t for t in T], over, BLUE, "MPI")
series(b, TP, [TT[0] / t for t in TT], omp_over, ORANGE, "OpenMP (Phase 1)")
b.plot(P, P, "--", color=MUTED, linewidth=1.2, label="ideal (p)")
b.set_title("Speedup vs. 1 process / 1 thread", color=TEXT)
b.set_xlabel("Processes / threads")
b.set_ylabel("Speedup")
b.set_xticks(P)
b.legend(fontsize=8)
fig.text(0.5, 0.005, cores_note, ha="center", color=MUTED, fontsize=8)
save(fig, "strong_scaling_graph.png")

# ---- weak scaling ----
w = read("weak_scaling.csv")
P = [int(r["procs"]) for r in w]
T = [float(r["T_median_s"]) for r in w]
E = [float(r["efficiency"]) for r in w]
over = [r["oversubscribed"] == "yes" for r in w]
rows_pr = int(w[0]["rows"])

fig, (a, b) = plt.subplots(1, 2, figsize=(11, 4.4))
series(a, P, [t * 1e3 for t in T], over, BLUE, "measured")
a.axhline(T[0] * 1e3, color=MUTED, linestyle="--", linewidth=1.2, label="ideal (constant)")
a.set_title(f"Weak scaling: {rows_pr / 1e6:.1f} M rows per process (median of 5)", color=TEXT)
a.set_xlabel("Processes")
a.set_ylabel("Kernel time (ms)")
a.set_xticks(P)
a.set_ylim(bottom=0)
a.legend(fontsize=8)

series(b, P, E, over, BLUE, "measured")
b.axhline(1.0, color=MUTED, linestyle="--", linewidth=1.2, label="ideal")
b.set_title("Weak-scaling efficiency  E = T1 / Tp", color=TEXT)
b.set_xlabel("Processes")
b.set_ylabel("Efficiency")
b.set_xticks(P)
b.set_ylim(0, 1.1)
b.legend(fontsize=8)
fig.text(0.5, 0.005, cores_note, ha="center", color=MUTED, fontsize=8)
save(fig, "weak_scaling_graph.png")
