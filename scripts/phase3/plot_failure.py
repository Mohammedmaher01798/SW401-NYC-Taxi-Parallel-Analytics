#!/usr/bin/env python3
"""Draw the task attempts of the failure experiment (attempts.csv from summarize_failure.py)."""

from __future__ import annotations

import argparse
import csv
from pathlib import Path

import matplotlib.pyplot as plt
from matplotlib.patches import Patch

COLORS = {"FINISHED": "#257de0", "FAILED": "#ec4647", "KILLED": "#8a8a8a"}


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("attempts_csv", type=Path)
    parser.add_argument("output_png", type=Path)
    args = parser.parse_args()

    with args.attempts_csv.open("r", encoding="utf-8", newline="") as handle:
        # Speculative attempts that never started have no worker and no times.
        rows = [row for row in csv.DictReader(handle) if row["start_s"]]
    if not rows:
        raise ValueError("no started attempts in the CSV")
    rows.sort(key=lambda row: (row["type"], row["attempt"]))

    fig, ax = plt.subplots(figsize=(10, 4.2))
    names = []
    for position, row in enumerate(rows):
        start, end = float(row["start_s"]), float(row["end_s"])
        ax.barh(position, max(end - start, 3), left=start, height=0.62, color=COLORS[row["outcome"]])
        note = row["worker"]
        if row["outcome"] == "FAILED":
            note += " stopped: attempt FAILED"
        elif row["outcome"] == "KILLED":
            note += " lost: attempt KILLED"
        ax.text(max(end, start + 3) + 5, position, note, va="center", fontsize=9, color="#191919")
        parts = row["attempt"].split("_")
        names.append(f"{row['type'].lower()} {int(parts[-2])}, attempt {parts[-1]}")

    ax.set_yticks(range(len(rows)), names)
    ax.invert_yaxis()
    ax.set_xlabel("Seconds since Job 1 started")
    ax.set_xlim(0, max(float(row["end_s"]) for row in rows) + 75)
    ax.grid(axis="x", color="#e2e2e2")
    ax.set_axisbelow(True)
    ax.spines[["top", "right", "left"]].set_visible(False)
    ax.tick_params(length=0)
    present = [state for state in COLORS if any(row["outcome"] == state for row in rows)]
    ax.legend(handles=[Patch(color=COLORS[state], label=state) for state in present],
              loc="lower center", bbox_to_anchor=(0.5, 1.0), ncols=3, frameon=False)
    fig.tight_layout()
    args.output_png.parent.mkdir(parents=True, exist_ok=True)
    fig.savefig(args.output_png, dpi=180)
    print(f"PLOT_CREATED,{args.output_png}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
