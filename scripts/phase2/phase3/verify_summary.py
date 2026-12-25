#!/usr/bin/env python3
"""Compare Phase 3 global summary values with the existing Serial checksum log."""

from __future__ import annotations

import argparse
import math
import re
from pathlib import Path


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("hadoop_summary", type=Path)
    parser.add_argument("serial_log", type=Path)
    args = parser.parse_args()

    values = {}
    for line in args.hadoop_summary.read_text(encoding="utf-8").splitlines():
        if "=" in line:
            key, value = line.split("=", 1)
            values[key.strip()] = value.strip()

    text = args.serial_log.read_text(encoding="utf-8", errors="replace")
    matches = re.findall(r"^CHECKSUM,(.*)$", text, flags=re.MULTILINE)
    if not matches:
        raise ValueError(f"No CHECKSUM line found in {args.serial_log}")
    checksum = {}
    for item in matches[-1].split(","):
        if "=" in item:
            key, value = item.split("=", 1)
            checksum[key.strip()] = value.strip()

    pairs = [
        ("total_trips", "trips"),
        ("hard_anomalies", "hard_anomalies"),
        ("z_anomalies", "z_anomalies"),
    ]
    errors = []
    for actual_key, reference_key in pairs:
        if int(values[actual_key]) != int(checksum[reference_key]):
            errors.append(
                f"{actual_key}: Hadoop={values[actual_key]} Serial={checksum[reference_key]}"
            )

    actual_max = float(values["max_fpm"])
    reference_max = float(checksum["max_fpm"])
    if not math.isclose(actual_max, reference_max, rel_tol=1e-8, abs_tol=1e-8):
        errors.append(f"max_fpm: Hadoop={actual_max} Serial={reference_max}")

    if errors:
        print(f"VERIFY,hadoop_summary_vs_serial,FAIL,mismatches={len(errors)}")
        for error in errors:
            print(f"MISMATCH,{error}")
        return 1

    print("VERIFY,hadoop_summary_vs_serial,PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
