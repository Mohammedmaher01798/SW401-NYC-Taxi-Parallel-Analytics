#!/usr/bin/env python3
"""Extract Hadoop MapReduce counters from the Job 1 section of two run logs."""

from __future__ import annotations

import argparse
import csv
import re
from pathlib import Path

COUNTERS = {
    "map_input_records": r"Map input records\s*=\s*([0-9,]+)",
    "map_output_records": r"Map output records\s*=\s*([0-9,]+)",
    "combine_input_records": r"Combine input records\s*=\s*([0-9,]+)",
    "combine_output_records": r"Combine output records\s*=\s*([0-9,]+)",
    "reduce_shuffle_bytes": r"Reduce shuffle bytes\s*=\s*([0-9,]+)",
}


def read_job1(path: Path) -> dict[str, int]:
    text = path.read_text(encoding="utf-8", errors="replace")
    # The second MapReduce job also has a combiner; this experiment compares Job 1 only.
    text = text.split("===== JOB 2:", 1)[0]
    values = {}
    for name, pattern in COUNTERS.items():
        matches = re.findall(pattern, text)
        if not matches:
            raise ValueError(f"{path}: counter {name} not found; did Job 1 finish?")
        values[name] = int(matches[-1].replace(",", ""))
    return values


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("without_combiner", type=Path)
    parser.add_argument("with_combiner", type=Path)
    parser.add_argument("output_csv", type=Path)
    args = parser.parse_args()

    rows = []
    for label, path in (("without_combiner", args.without_combiner), ("with_combiner", args.with_combiner)):
        row = {"configuration": label}
        row.update(read_job1(path))
        rows.append(row)

    args.output_csv.parent.mkdir(parents=True, exist_ok=True)
    with args.output_csv.open("w", encoding="utf-8", newline="") as handle:
        writer = csv.DictWriter(handle, fieldnames=list(rows[0].keys()))
        writer.writeheader()
        writer.writerows(rows)
    print(f"COMBINER_COUNTERS_CSV,{args.output_csv}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
