#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$ROOT"
LOG_DIR="$ROOT/results/phase3/comparison_logs"
BIN_DIR="$ROOT/bin"
mkdir -p "$LOG_DIR" "$BIN_DIR"

for dataset in data/sample_100mb.csv data/sample_500mb.csv data/clean_full.csv; do
    [[ -f "$dataset" ]] || { echo "ERROR: missing dataset: $dataset. Run preprocessing first." >&2; exit 1; }
done

for tool in g++ mpicxx mpirun python3; do
    command -v "$tool" >/dev/null 2>&1 || { echo "ERROR: missing required tool: $tool" >&2; exit 1; }
done

# Compile the existing Phase 1 and Phase 2 implementations without modifying them.
g++ -O3 -fopenmp -std=c++17 src/sequential.cpp -o "$BIN_DIR/sequential"
g++ -O3 -fopenmp -std=c++17 src/parallel_omp.cpp -o "$BIN_DIR/parallel_omp"
mpicxx -O3 -fopenmp -std=c++17 src/mpi_analytics.cpp -o "$BIN_DIR/mpi_analytics"

run_one_dataset() {
    local dataset="$1" label="$2"
    local rep
    for rep in 1 2 3; do
        echo "===== $label / repetition $rep ====="

        "$BIN_DIR/sequential" "$dataset" 1 "$ROOT/results/phase3/${label}_serial_r${rep}.csv" \
            > "$LOG_DIR/${label}_serial_r${rep}.log" 2>&1
        printf 'DATASET_BYTES,%s\n' "$(stat -c '%s' "$dataset")" >> "$LOG_DIR/${label}_serial_r${rep}.log"

        "$BIN_DIR/parallel_omp" "$dataset" scaling 1 > "$LOG_DIR/${label}_omp_r${rep}.log" 2>&1
        for threads in 1 2 4 8; do
            grep -q "^VERIFY,scaling_T${threads},PASS" "$LOG_DIR/${label}_omp_r${rep}.log" || {
                echo "ERROR: OpenMP correctness check failed for T=$threads on $dataset" >&2
                exit 1
            }
        done

        mpirun --oversubscribe -np 4 "$BIN_DIR/mpi_analytics" "$dataset" \
            --reps 1 --verify --out "$ROOT/results/phase3/${label}_mpi_r${rep}.csv" \
            > "$LOG_DIR/${label}_mpi_r${rep}.log" 2>&1
        grep -q '^VERIFY,mpi_vs_serial,PASS' "$LOG_DIR/${label}_mpi_r${rep}.log" || {
            echo "ERROR: MPI correctness check failed on $dataset" >&2
            exit 1
        }

        bash scripts/phase3/run_hadoop.sh "$dataset" "${label}_r${rep}" yes clean \
            > "$LOG_DIR/${label}_hadoop_r${rep}.log" 2>&1

        hadoop_csv="$(sed -n 's/^HADOOP_RESULT_CSV,//p' "$LOG_DIR/${label}_hadoop_r${rep}.log" | tail -n1)"
        hadoop_summary="$(sed -n 's/^HADOOP_SUMMARY,//p' "$LOG_DIR/${label}_hadoop_r${rep}.log" | tail -n1)"
        python3 scripts/phase3/verify_results.py "$hadoop_csv" \
            "$ROOT/results/phase3/${label}_serial_r${rep}.csv" --label "${label}_hadoop_vs_serial"
        python3 scripts/phase3/verify_results.py "$hadoop_csv" \
            "$ROOT/results/phase3/${label}_mpi_r${rep}.csv" --label "${label}_hadoop_vs_mpi"
        python3 scripts/phase3/verify_summary.py "$hadoop_summary" \
            "$LOG_DIR/${label}_serial_r${rep}.log"
    done
}

run_one_dataset data/sample_100mb.csv 100mb
run_one_dataset data/sample_500mb.csv 500mb
run_one_dataset data/clean_full.csv full

python3 scripts/phase3/summarize_comparison.py \
    "$LOG_DIR" "$ROOT/results/phase3/comparison_summary.csv"

echo "Completed. Review results/phase3/comparison_summary.csv before preparing plots."
