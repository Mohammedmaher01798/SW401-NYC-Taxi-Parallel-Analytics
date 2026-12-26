#!/usr/bin/env python3
"""Plot the four-model comparison table produced by summarize_comparison.py."""

from __future__ import annotations

import argparse
import csv
from pathlib import Path

import matplotlib.pyplot as plt


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("comparison_csv", type=Path)
    parser.add_argument("output_png", type=Path)
    args = parser.parse_args()

    with args.comparison_csv.open("r", encoding="utf-8", newline="") as handle:
        rows = list(csv.DictReader(handle))
    if not rows:
        raise ValueError("The comparison CSV is empty")

    labels = [f"{int(row['size_bytes']) / 1e6:.0f} MB" for row in rows]
    labels = [label + (" (full)" if row["dataset"] == "full" else "") for label, row in zip(labels, rows)]
    series = [
        ("Serial (load + compute)", "serial_total_seconds", "#257de0"),
        ("OpenMP, 4 threads (load + compute)", "openmp_total_seconds", "#f47230"),
        ("MPI, 4 processes (distribute + compute)", "mpi_total_seconds", "#00b894"),
        ("Hadoop, 3 workers (two jobs, after upload)", "hadoop_2_job_pipeline_seconds", "#f2a600"),
    ]

    x = list(range(len(labels)))
    width = 0.2
    fig, ax = plt.subplots(figsize=(10, 4.6))
    offsets = [-1.5, -0.5, 0.5, 1.5]
    for (name, column, color), offset in zip(series, offsets):
        values = [float(row[column]) for row in rows]
        positions = [value + offset * width for value in x]
        bars = ax.bar(positions, values, width=width * 0.94, label=name, color=color)
        texts = [f"{value:.1f}" if value >= 10 else f"{value:.2f}" for value in values]
        ax.bar_label(bars, labels=texts, fontsize=10, color="#191919", padding=2)

    ax.set_xticks(x, labels)
    # Hadoop is orders of magnitude slower here, so a linear axis would hide the other models.
    ax.set_yscale("log")
    ax.set_ylim(0.05, 900)
    ax.set_yticks([0.1, 1, 10, 100], ["0.1", "1", "10", "100"])
    ax.set_ylabel("Median time (s, log scale)")
    ax.legend(loc="upper center", bbox_to_anchor=(0.5, 1.2), ncols=2, frameon=False, fontsize=10)
    ax.grid(axis="y", color="#e2e2e2")
    ax.set_axisbelow(True)
    ax.spines[["top", "right", "left"]].set_visible(False)
    ax.tick_params(length=0, which="both")
    fig.tight_layout()
    args.output_png.parent.mkdir(parents=True, exist_ok=True)
    fig.savefig(args.output_png, dpi=180)
    print(f"PLOT_CREATED,{args.output_png}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
