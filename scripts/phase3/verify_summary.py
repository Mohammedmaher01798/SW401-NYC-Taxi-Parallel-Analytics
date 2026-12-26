#!/usr/bin/env python3
"""Compare Phase 3 global totals with the Serial checksum and the Phase 1 reference.

CHECKSUM lines print money and max_fpm with two decimals, so those fields are
compared to that precision. All counts must match exactly.
"""

from __future__ import annotations

import argparse
import math
import re
from pathlib import Path

# Verified Phase 1 checksums, keyed by row count (clean_full, sample_500mb, sample_100mb).
PHASE1_REFERENCE = {
    23592248: "trips=23592248,total_fare=460207047.62,total_revenue=674674397.89,"
              "z_anomalies=26484,hard_anomalies=51792,max_fpm=257989.08",
    14570340: "trips=14570340,total_fare=284372916.06,total_revenue=416811784.84,"
              "z_anomalies=17385,hard_anomalies=31816,max_fpm=257989.08",
    2914997: "trips=2914997,total_fare=56780400.80,total_revenue=83268458.17,"
             "z_anomalies=6618,hard_anomalies=6439,max_fpm=35000.00",
}
COUNTS = [("total_trips", "trips"), ("hard_anomalies", "hard_anomalies"), ("z_anomalies", "z_anomalies")]
TWO_DECIMALS = [("total_fare", "total_fare"), ("total_revenue", "total_revenue"), ("max_fpm", "max_fpm")]


def parse_pairs(items: list[str]) -> dict[str, str]:
    return {k.strip(): v.strip() for k, v in (item.split("=", 1) for item in items if "=" in item)}


def compare(hadoop: dict[str, str], checksum: dict[str, str], label: str) -> bool:
    errors = []
    for ours, theirs in COUNTS:
        if int(hadoop[ours]) != int(checksum[theirs]):
            errors.append(f"{ours}: Hadoop={hadoop[ours]} reference={checksum[theirs]}")
    for ours, theirs in TWO_DECIMALS:
        # Half a cent of rounding on each side.
        if not math.isclose(float(hadoop[ours]), float(checksum[theirs]), rel_tol=0.0, abs_tol=0.0101):
            errors.append(f"{ours}: Hadoop={hadoop[ours]} reference={checksum[theirs]}")
    print(f"VERIFY,{label},{'FAIL' if errors else 'PASS'},mismatches={len(errors)}")
    for error in errors:
        print(f"MISMATCH,{error}")
    return not errors


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("hadoop_summary", type=Path)
    parser.add_argument("serial_log", type=Path, nargs="?", help="Log holding a CHECKSUM line")
    parser.add_argument("--label", default="hadoop_summary")
    args = parser.parse_args()

    hadoop = parse_pairs(args.hadoop_summary.read_text(encoding="utf-8").splitlines())
    ok = True

    if args.serial_log:
        text = args.serial_log.read_text(encoding="utf-8", errors="replace")
        matches = re.findall(r"^CHECKSUM,(.*)$", text, flags=re.MULTILINE)
        if not matches:
            raise ValueError(f"No CHECKSUM line found in {args.serial_log}")
        ok &= compare(hadoop, parse_pairs(matches[-1].split(",")), f"{args.label}_vs_serial")

    reference = PHASE1_REFERENCE.get(int(hadoop["total_trips"]))
    if reference:
        ok &= compare(hadoop, parse_pairs(reference.split(",")), f"{args.label}_vs_phase1_reference")
    else:
        print(f"NOTE,{args.label},{hadoop['total_trips']} rows is not a Phase 1 dataset; reference check skipped")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
