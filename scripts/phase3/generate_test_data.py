#!/usr/bin/env python3
"""Generate a tiny deterministic CSV for Phase 3 local mapper/reducer tests."""

from __future__ import annotations

import argparse
import csv
from pathlib import Path


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.parent.mkdir(parents=True, exist_ok=True)

    with args.output.open("w", encoding="utf-8", newline="") as handle:
        writer = csv.writer(handle, lineterminator="\n")
        writer.writerow(
            [
                "PULocationID", "DOLocationID", "pickup_hour", "passenger_count",
                "trip_distance", "fare_amount", "tip_amount", "total_amount"
            ]
        )
        # Bin (1, 8): 30 trips at $5/mile and one $50/mile outlier.
        for _ in range(30):
            writer.writerow([1, 2, 8, 1, 2.00, 10.00, 1.00, 12.00])
        writer.writerow([1, 2, 8, 1, 1.00, 50.00, 2.00, 53.00])
        # Bin (2, 9): one hard anomaly (> $100/mile), but too few trips for z-score.
        writer.writerow([2, 3, 9, 1, 0.50, 100.00, 5.00, 110.00])
        # Bin (3, 10): exactly $100/mile is not a hard anomaly (rule is strictly > 100).
        writer.writerow([3, 4, 10, 1, 1.00, 100.00, 0.00, 100.00])

    print(f"TEST_DATA_CREATED,{args.output},rows=33")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
