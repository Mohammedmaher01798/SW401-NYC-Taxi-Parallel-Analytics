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

    labels = [row["dataset"] for row in rows]
    series = [
        ("Serial (load + compute)", "serial_total_seconds"),
        ("OpenMP (load + 4-thread compute)", "openmp_total_seconds"),
        ("MPI (distribute + 4-rank compute)", "mpi_total_seconds"),
        ("Hadoop (two-job pipeline)", "hadoop_2_job_pipeline_seconds"),
    ]

    x = list(range(len(labels)))
    width = 0.19
    fig, ax = plt.subplots(figsize=(10, 6))
    offsets = [-1.5, -0.5, 0.5, 1.5]
    for (name, column), offset in zip(series, offsets):
        values = [float(row[column]) for row in rows]
        positions = [value + offset * width for value in x]
        ax.bar(positions, values, width=width, label=name)

    ax.set_xticks(x, labels)
    ax.set_xlabel("Dataset")
    ax.set_ylabel("Median execution time (seconds)")
    ax.set_title("NYC Taxi Analytics: Serial vs OpenMP vs MPI vs Hadoop")
    ax.legend()
    ax.grid(axis="y", alpha=0.25)
    fig.tight_layout()
    args.output_png.parent.mkdir(parents=True, exist_ok=True)
    fig.savefig(args.output_png, dpi=180)
    print(f"PLOT_CREATED,{args.output_png}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
