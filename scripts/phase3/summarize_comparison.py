#!/usr/bin/env python3
"""Collect the median Serial/OpenMP/MPI/Hadoop times from run_comparison.sh logs."""

from __future__ import annotations

import argparse
import csv
import re
import statistics
from pathlib import Path


def last_float(pattern: str, text: str, description: str) -> float:
    matches = re.findall(pattern, text, flags=re.MULTILINE)
    if not matches:
        raise ValueError(f"Could not find {description} in run log")
    return float(matches[-1])


def parse_serial(path: Path) -> tuple[float, float]:
    text = path.read_text(encoding="utf-8", errors="replace")
    load = last_float(r"^LOAD_SECONDS,([0-9.eE+-]+)", text, "LOAD_SECONDS")
    compute = last_float(r"^SEQ_MEDIAN,([0-9.eE+-]+)", text, "SEQ_MEDIAN")
    return load, compute


def parse_openmp(path: Path) -> tuple[float, float]:
    text = path.read_text(encoding="utf-8", errors="replace")
    load = last_float(r"^DATASET,.*load_seconds=([0-9.eE+-]+)", text, "OpenMP load_seconds")
    values = re.findall(r"^SCALE,4,\d+,([0-9.eE+-]+)", text, flags=re.MULTILINE)
    if not values:
        raise ValueError(f"Could not find four-thread OpenMP SCALE rows in {path}")
    return load, statistics.median(float(value) for value in values)


def parse_mpi(path: Path) -> tuple[float, float]:
    text = path.read_text(encoding="utf-8", errors="replace")
    load = last_float(r"^DISTRIBUTE_SECONDS,([0-9.eE+-]+)", text, "DISTRIBUTE_SECONDS")
    compute = last_float(r"^MPI_MEDIAN,4,([0-9.eE+-]+)", text, "four-rank MPI_MEDIAN")
    return load, compute


def parse_hadoop(path: Path) -> tuple[float, float]:
    text = path.read_text(encoding="utf-8", errors="replace")
    pipeline = last_float(
        r"^HADOOP_PIPELINE_SECONDS,([0-9.eE+-]+)", text, "HADOOP_PIPELINE_SECONDS"
    )
    upload = last_float(
        r"^HDFS_UPLOAD_SECONDS,([0-9.eE+-]+)", text, "HDFS_UPLOAD_SECONDS"
    )
    return pipeline, upload


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("log_directory", type=Path)
    parser.add_argument("output_csv", type=Path)
    parser.add_argument("--labels", nargs="+", default=["100mb", "500mb", "full"])
    args = parser.parse_args()

    args.output_csv.parent.mkdir(parents=True, exist_ok=True)
    rows = []
    for label in args.labels:
        serial_logs = [args.log_directory / f"{label}_serial_r{i}.log" for i in range(1, 4)]
        omp_logs = [args.log_directory / f"{label}_omp_r{i}.log" for i in range(1, 4)]
        mpi_logs = [args.log_directory / f"{label}_mpi_r{i}.log" for i in range(1, 4)]
        hadoop_logs = [args.log_directory / f"{label}_hadoop_r{i}.log" for i in range(1, 4)]
        for group in (serial_logs, omp_logs, mpi_logs, hadoop_logs):
            for path in group:
                if not path.is_file():
                    raise FileNotFoundError(f"Missing benchmark log: {path}")

        size_bytes = next(
            (int(m.group(1)) for p in serial_logs
             if (m := re.search(r"DATASET_BYTES,(\d+)", p.read_text(encoding="utf-8", errors="replace")))),
            0,
        )
        serial_parts = [parse_serial(path) for path in serial_logs]
        omp_parts = [parse_openmp(path) for path in omp_logs]
        mpi_parts = [parse_mpi(path) for path in mpi_logs]
        serial_load = statistics.median(item[0] for item in serial_parts)
        serial_compute = statistics.median(item[1] for item in serial_parts)
        omp_load = statistics.median(item[0] for item in omp_parts)
        omp_compute = statistics.median(item[1] for item in omp_parts)
        mpi_load = statistics.median(item[0] for item in mpi_parts)
        mpi_compute = statistics.median(item[1] for item in mpi_parts)
        hadoop_parts = [parse_hadoop(path) for path in hadoop_logs]
        hadoop = statistics.median(item[0] for item in hadoop_parts)
        hadoop_upload = statistics.median(item[1] for item in hadoop_parts)
        hadoop_end_to_end = hadoop + hadoop_upload
        serial_total = serial_load + serial_compute
        omp_total = omp_load + omp_compute
        mpi_total = mpi_load + mpi_compute
        rows.append(
            {
                "dataset": label,
                "size_bytes": size_bytes,
                "serial_load_seconds": f"{serial_load:.6f}",
                "serial_compute_seconds": f"{serial_compute:.6f}",
                "serial_total_seconds": f"{serial_total:.6f}",
                "openmp_load_seconds": f"{omp_load:.6f}",
                "openmp_4_threads_compute_seconds": f"{omp_compute:.6f}",
                "openmp_total_seconds": f"{omp_total:.6f}",
                "mpi_distribute_seconds": f"{mpi_load:.6f}",
                "mpi_4_processes_compute_seconds": f"{mpi_compute:.6f}",
                "mpi_total_seconds": f"{mpi_total:.6f}",
                "hadoop_hdfs_upload_seconds": f"{hadoop_upload:.6f}",
                "hadoop_2_job_pipeline_seconds": f"{hadoop:.6f}",
                "hadoop_end_to_end_seconds": f"{hadoop_end_to_end:.6f}",
                "serial_total_over_hadoop_pipeline_speedup": f"{serial_total / hadoop:.6f}" if hadoop > 0 else "",
                "serial_total_over_hadoop_end_to_end_speedup": f"{serial_total / hadoop_end_to_end:.6f}" if hadoop_end_to_end > 0 else "",
            }
        )

    fieldnames = list(rows[0].keys())
    with args.output_csv.open("w", encoding="utf-8", newline="") as handle:
        writer = csv.DictWriter(handle, fieldnames=fieldnames)
        writer.writeheader()
        writer.writerows(rows)
    print(f"COMPARISON_CSV,{args.output_csv}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
