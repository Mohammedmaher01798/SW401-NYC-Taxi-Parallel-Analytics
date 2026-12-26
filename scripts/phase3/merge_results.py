#!/usr/bin/env python3
"""Merge aggregate bins and anomaly counts into the Phase 1/2 CSV schema."""

from __future__ import annotations

import argparse
import csv
from pathlib import Path

HEADER = [
    "zone",
    "hour",
    "trips",
    "avg_distance",
    "total_fare",
    "total_revenue",
    "avg_tip_pct",
    "avg_fare_per_mile",
    "anomalies",
]


def read_anomaly_counts(path: Path) -> dict[str, int]:
    counts: dict[str, int] = {}
    if not path.exists():
        return counts
    with path.open("r", encoding="utf-8") as handle:
        for line_number, raw in enumerate(handle, start=1):
            line = raw.rstrip("\r\n")
            if not line:
                continue
            try:
                key, value = line.split("\t", 1)
                counts[key] = counts.get(key, 0) + int(value)
            except Exception as exc:
                raise ValueError(f"Invalid anomaly count at {path}:{line_number}: {line!r}") from exc
    return counts


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("aggregates", type=Path)
    parser.add_argument("anomalies", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--summary", type=Path, required=True)
    args = parser.parse_args()

    anomaly_counts = read_anomaly_counts(args.anomalies)
    bins: dict[str, tuple[list[str], int]] = {}

    total_trips = 0
    hard_anomalies = 0
    max_fpm = 0.0
    used_bins = 0
    total_fare = 0.0
    total_revenue = 0.0

    with args.aggregates.open("r", encoding="utf-8") as handle:
        for line_number, raw in enumerate(handle, start=1):
            line = raw.rstrip("\r\n")
            if not line:
                continue
            try:
                key, payload = line.split("\t", 1)
            except ValueError:
                raise ValueError(f"Invalid aggregate line {line_number}: {line!r}") from None
            if not key.startswith("B"):
                continue
            fields = payload.split(",")
            if len(fields) != 10:
                raise ValueError(
                    f"Aggregate line {line_number}: expected 10 fields, got {len(fields)}"
                )
            trips = int(fields[0])
            total_fare += float(fields[2])
            total_revenue += float(fields[3])
            hard = int(fields[7])
            bin_max_fpm = float(fields[8])
            if trips <= 0:
                continue

            total_trips += trips
            hard_anomalies += hard
            max_fpm = max(max_fpm, bin_max_fpm)
            used_bins += 1
            bins[key] = (fields, 0)

    for key in anomaly_counts:
        if key not in bins:
            raise ValueError(f"Anomaly output refers to a bin missing from Job 1: {key}")

    args.output.parent.mkdir(parents=True, exist_ok=True)
    with args.output.open("w", encoding="utf-8", newline="") as handle:
        writer = csv.writer(handle, lineterminator="\n")
        writer.writerow(HEADER)
        for key in sorted(bins):
            fields, _ = bins[key]
            bin_index = int(key[1:])
            zone, hour = divmod(bin_index, 24)
            trips = int(fields[0])
            sum_distance = float(fields[1])
            sum_fare = float(fields[2])
            sum_total = float(fields[3])
            sum_tip_pct = float(fields[4])
            sum_fpm = float(fields[5])
            anomalies = anomaly_counts.get(key, 0)

            writer.writerow(
                [
                    zone,
                    hour,
                    trips,
                    f"{sum_distance / trips:.6f}",
                    f"{sum_fare:.2f}",
                    f"{sum_total:.2f}",
                    f"{sum_tip_pct / trips:.6f}",
                    f"{sum_fpm / trips:.6f}",
                    anomalies,
                ]
            )

    z_anomalies = sum(anomaly_counts.values())
    args.summary.parent.mkdir(parents=True, exist_ok=True)
    args.summary.write_text(
        "Phase 3 Hadoop summary\n"
        f"total_trips={total_trips}\n"
        f"used_bins={used_bins}\n"
        f"total_fare={total_fare:.2f}\n"
        f"total_revenue={total_revenue:.2f}\n"
        f"hard_anomalies={hard_anomalies}\n"
        f"z_anomalies={z_anomalies}\n"
        f"max_fpm={max_fpm:.17g}\n",
        encoding="utf-8",
    )
    print(
        f"HADOOP_SUMMARY,trips={total_trips},used_bins={used_bins},"
        f"hard_anomalies={hard_anomalies},z_anomalies={z_anomalies},max_fpm={max_fpm:.6f}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
