#!/usr/bin/env python3
"""Turn the raw evidence of the worker-failure experiment into two small tables.

  attempts.csv         every task attempt of Job 1: worker, start/end, outcome (from the job history file)
  block_locations.csv  which DataNodes held each input block before the failure and after the job (from fsck)
"""

from __future__ import annotations

import argparse
import csv
import json
import re
from collections import Counter
from pathlib import Path


def read_attempts(path: Path) -> list[dict[str, str]]:
    attempts: dict[str, dict] = {}
    job_start = None
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        if not line.startswith("{"):
            continue
        record = json.loads(line)
        kind = record.get("type", "")
        if not record.get("event"):
            continue
        event = next(iter(record["event"].values()))
        if kind == "JOB_INITED":
            job_start = event["launchTime"]
        if "ATTEMPT" not in kind:
            continue
        row = attempts.setdefault(
            event["attemptId"], {"attempt": event["attemptId"], "type": event["taskType"], "outcome": "RUNNING"}
        )
        host = event.get("trackerName") or event.get("hostname")
        if host and "worker" in str(host):
            row["worker"] = re.search(r"worker\d", str(host)).group(0)
        if kind.endswith("_STARTED"):
            row["start"] = event["startTime"]
        else:
            row["end"] = event["finishTime"]
            row["outcome"] = kind.rsplit("_", 1)[1]
            error = event.get("error")
            row["reason"] = " ".join(str(error.get("string", "") if isinstance(error, dict) else error or "").split())[:200]
    rows = []
    for row in sorted(attempts.values(), key=lambda r: (r["type"], r["attempt"])):
        for column in ("start", "end"):
            value = row.pop(column, None)
            valid = value and value > 0 and job_start
            row[f"{column}_s"] = f"{(value - job_start) / 1000:.1f}" if valid else ""
        rows.append(row)
    return rows


def read_blocks(path: Path) -> dict[str, list[str]]:
    blocks = {}
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        match = re.search(r"(blk_\d+)_\d+ len=", line)
        if match:
            blocks[match.group(1)] = sorted(re.findall(r"DatanodeInfoWithStorage\[([\d.]+):", line))
    return blocks


def read_hosts(path: Path) -> dict[str, str]:
    text = path.read_text(encoding="utf-8", errors="replace")
    return dict(re.findall(r"^Name: ([\d.]+):\d+.*\nHostname: (\S+)", text, flags=re.MULTILINE))


def write_csv(path: Path, fields: list[str], rows: list[dict[str, str]]) -> None:
    with path.open("w", encoding="utf-8", newline="") as handle:
        writer = csv.DictWriter(handle, fieldnames=fields, restval="", lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("directory", type=Path, help="results/phase3/failure_experiment")
    args = parser.parse_args()
    out = args.directory

    attempts = read_attempts(out / "job1.jhist")
    write_csv(out / "attempts.csv", ["attempt", "type", "worker", "start_s", "end_s", "outcome", "reason"], attempts)
    for (kind, outcome), count in sorted(Counter((r["type"], r["outcome"]) for r in attempts).items()):
        print(f"ATTEMPTS,{kind},{outcome},{count}")

    hosts = read_hosts(out / "1_before_failure_dfsadmin_report.txt")
    before = read_blocks(out / "1_before_failure_fsck.txt")
    after = read_blocks(out / "3_after_job_fsck.txt")
    rows = []
    for block, old in before.items():
        new = after.get(block, [])
        rows.append(
            {
                "block": block,
                "before_failure": " ".join(sorted(hosts.get(ip, ip) for ip in old)),
                "after_job": " ".join(sorted(hosts.get(ip, ip) for ip in new)),
                "re_replicated": "yes" if set(new) - set(old) else "no",
            }
        )
    write_csv(out / "block_locations.csv", ["block", "before_failure", "after_job", "re_replicated"], rows)
    moved = sum(row["re_replicated"] == "yes" for row in rows)
    print(f"BLOCKS,total={len(rows)},re_replicated={moved}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
