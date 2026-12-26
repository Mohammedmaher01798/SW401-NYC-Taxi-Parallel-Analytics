#!/usr/bin/env python3
"""Extract bin thresholds from Job 1's Hadoop Streaming reducer output."""

from __future__ import annotations

import argparse
import math
from pathlib import Path


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("aggregates", type=Path, help="Merged Job 1 part-r-* output")
    parser.add_argument("thresholds", type=Path, help="Output TSV distributed to Job 2 mappers")
    args = parser.parse_args()

    written = 0
    with args.aggregates.open("r", encoding="utf-8") as source, args.thresholds.open(
        "w", encoding="utf-8", newline="\n"
    ) as target:
        for line_number, raw in enumerate(source, start=1):
            line = raw.rstrip("\r\n")
            if not line:
                continue
            try:
                key, payload = line.split("\t", 1)
            except ValueError:
                raise ValueError(f"Line {line_number}: expected key<TAB>payload") from None
            if not key.startswith("B"):
                continue
            fields = payload.split(",")
            if len(fields) != 10:
                raise ValueError(
                    f"Line {line_number}: expected 10 aggregate fields, got {len(fields)}"
                )
            threshold = float(fields[9])
            if not math.isfinite(threshold) and threshold != 1.0e300:
                raise ValueError(f"Line {line_number}: non-finite threshold")
            target.write(f"{key}\t{threshold:.17g}\n")
            written += 1

    if written == 0:
        raise RuntimeError("No bin thresholds were found in the aggregate output")
    print(f"THRESHOLDS_WRITTEN,{written},{args.thresholds}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
