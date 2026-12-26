#!/usr/bin/env python3
"""Compare a Phase 3 CSV with the existing Serial/OpenMP/MPI result CSV."""

from __future__ import annotations

import argparse
import csv
import math
from pathlib import Path

INTEGER_COLUMNS = {"trips", "anomalies"}
FLOAT_TOLERANCES = {
    "avg_distance": 1.0e-5,
    "total_fare": 0.011,
    "total_revenue": 0.011,
    "avg_tip_pct": 1.0e-5,
    "avg_fare_per_mile": 1.0e-5,
}


def read_rows(path: Path) -> dict[tuple[int, int], dict[str, str]]:
    with path.open("r", encoding="utf-8", newline="") as handle:
        reader = csv.DictReader(handle)
        required = {
            "zone", "hour", "trips", "avg_distance", "total_fare",
            "total_revenue", "avg_tip_pct", "avg_fare_per_mile", "anomalies"
        }
        if not reader.fieldnames or not required.issubset(reader.fieldnames):
            raise ValueError(f"Unexpected result columns in {path}: {reader.fieldnames}")
        rows = {}
        for row in reader:
            key = (int(row["zone"]), int(row["hour"]))
            if key in rows:
                raise ValueError(f"Duplicate zone/hour key {key} in {path}")
            rows[key] = row
        return rows


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("actual", type=Path)
    parser.add_argument("reference", type=Path)
    parser.add_argument("--label", default="hadoop_vs_reference")
    args = parser.parse_args()

    actual = read_rows(args.actual)
    reference = read_rows(args.reference)
    mismatches: list[str] = []

    if actual.keys() != reference.keys():
        missing = sorted(reference.keys() - actual.keys())
        extra = sorted(actual.keys() - reference.keys())
        mismatches.append(f"zone/hour keys differ: missing={len(missing)}, extra={len(extra)}")

    for key in sorted(actual.keys() & reference.keys()):
        for column in INTEGER_COLUMNS:
            if int(actual[key][column]) != int(reference[key][column]):
                mismatches.append(
                    f"{key} {column}: {actual[key][column]} != {reference[key][column]}"
                )
        for column, tolerance in FLOAT_TOLERANCES.items():
            left = float(actual[key][column])
            right = float(reference[key][column])
            if not math.isclose(left, right, rel_tol=1.0e-7, abs_tol=tolerance):
                mismatches.append(
                    f"{key} {column}: {left:.9g} != {right:.9g} (tol={tolerance})"
                )

    if mismatches:
        print(f"VERIFY,{args.label},FAIL,mismatches={len(mismatches)}")
        for item in mismatches[:30]:
            print(f"MISMATCH,{item}")
        return 1

    print(f"VERIFY,{args.label},PASS,bins={len(actual)},mismatched_bins=0")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
