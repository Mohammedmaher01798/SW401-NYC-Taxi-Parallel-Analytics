#!/usr/bin/env bash
# Serial / OpenMP / MPI / Hadoop comparison: 3 repetitions per dataset, median reported.
#
# Usage: bash scripts/phase3/run_comparison.sh [100mb] [500mb] [full]     (default: all three)
#
# Finished repetitions are kept, so an interrupted run can simply be started again.
# To measure everything from scratch, delete results/phase3/comparison_logs first.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/common.sh"
cd "$ROOT"
LOG_DIR="results/phase3/comparison_logs"
BIN_DIR="bin"
declare -A FILES=([100mb]=data/sample_100mb.csv [500mb]=data/sample_500mb.csv [full]=data/clean_full.csv)
LABELS=("$@")
[[ ${#LABELS[@]} -gt 0 ]] || LABELS=(100mb 500mb full)

for label in "${LABELS[@]}"; do
    [[ -n "${FILES[$label]:-}" ]] || die "unknown dataset '$label' (use 100mb, 500mb or full)"
    [[ -f "${FILES[$label]}" ]] || die "missing dataset: ${FILES[$label]}. Run preprocessing first."
done
for tool in g++ mpicxx mpirun python3; do
    command -v "$tool" >/dev/null 2>&1 || die "missing required tool: $tool"
done
require_cluster
prepare_output_dirs
mkdir -p "$LOG_DIR" "$BIN_DIR"

# Compile the existing Phase 1 and Phase 2 implementations without modifying them.
g++ -O3 -fopenmp -std=c++17 src/sequential.cpp -o "$BIN_DIR/sequential"
g++ -O3 -fopenmp -std=c++17 src/parallel_omp.cpp -o "$BIN_DIR/parallel_omp"
mpicxx -O3 -fopenmp -std=c++17 src/mpi_analytics.cpp -o "$BIN_DIR/mpi_analytics"

MPI_FLAGS=(-np 4)
[[ "$(nproc)" -ge 4 ]] || MPI_FLAGS+=(--oversubscribe)
[[ "$(id -u)" -ne 0 ]] || MPI_FLAGS+=(--allow-run-as-root)

run_one_repetition() {
    local dataset="$1" label="$2" rep="$3"
    local done_file="$LOG_DIR/${label}_r${rep}.verified"
    if [[ -f "$done_file" ]]; then
        echo "===== $label / repetition $rep: already measured, skipped ====="
        return
    fi
    echo "===== $label / repetition $rep ====="

    # Each program does its own warm-up pass and then reports the median of 5 kernel runs.
    local serial_log="$LOG_DIR/${label}_serial_r${rep}.log" omp_log="$LOG_DIR/${label}_omp_r${rep}.log"
    local mpi_log="$LOG_DIR/${label}_mpi_r${rep}.log" hadoop_log="$LOG_DIR/${label}_hadoop_r${rep}.log"
    local serial_csv="$LOG_DIR/${label}_serial_r${rep}.csv" mpi_csv="$LOG_DIR/${label}_mpi_r${rep}.csv"

    "$BIN_DIR/sequential" "$dataset" 5 "$serial_csv" > "$serial_log" 2>&1
    printf 'DATASET_BYTES,%s\n' "$(stat -c '%s' "$dataset")" >> "$serial_log"

    "$BIN_DIR/parallel_omp" "$dataset" scaling 5 > "$omp_log" 2>&1
    grep -q '^VERIFY,scaling_T4,PASS' "$omp_log" && ! grep -q '^VERIFY,.*FAIL' "$omp_log" ||
        die "OpenMP correctness check failed on $dataset; see $omp_log"

    mpirun "${MPI_FLAGS[@]}" "$BIN_DIR/mpi_analytics" "$dataset" --reps 5 --verify --out "$mpi_csv" \
        > "$mpi_log" 2>&1 || die "MPI run failed on $dataset; see $mpi_log"
    grep -q '^VERIFY,mpi_vs_serial,PASS' "$mpi_log" ||
        die "MPI correctness check failed on $dataset; see $mpi_log"

    bash scripts/phase3/run_hadoop.sh "$dataset" "${label}_r${rep}" yes clean > "$hadoop_log" 2>&1 ||
        die "Hadoop run failed on $dataset; see $hadoop_log"

    local hadoop_csv hadoop_summary
    hadoop_csv="$(sed -n 's/^HADOOP_RESULT_CSV,//p' "$hadoop_log" | tail -n1)"
    hadoop_summary="$(sed -n 's/^HADOOP_SUMMARY_FILE,//p' "$hadoop_log" | tail -n1)"
    {
        python3 scripts/phase3/verify_results.py "$hadoop_csv" "$serial_csv" --label "${label}_r${rep}_hadoop_vs_serial"
        python3 scripts/phase3/verify_results.py "$hadoop_csv" "$mpi_csv" --label "${label}_r${rep}_hadoop_vs_mpi"
        python3 scripts/phase3/verify_summary.py "$hadoop_summary" "$serial_log" --label "${label}_r${rep}_hadoop"
    } | tee "$done_file.tmp"
    mv "$done_file.tmp" "$done_file"
    grep -E '^HADOOP_PIPELINE_SECONDS|^HDFS_UPLOAD_SECONDS' "$hadoop_log"
}

warmup_done=no
for label in "${LABELS[@]}"; do
    for rep in 1 2 3; do
        if [[ "$warmup_done" == no && ! -f "$LOG_DIR/${label}_r${rep}.verified" ]]; then
            echo "===== untimed Hadoop warm-up ====="
            bash scripts/phase3/run_hadoop.sh "${FILES[${LABELS[0]}]}" warmup yes clean \
                > "$LOG_DIR/hadoop_warmup.log" 2>&1 || die "Hadoop warm-up failed; see $LOG_DIR/hadoop_warmup.log"
            warmup_done=yes
        fi
        run_one_repetition "${FILES[$label]}" "$label" "$rep"
    done
done

cat "$LOG_DIR"/*.verified > results/phase3/verification.txt
python3 scripts/phase3/summarize_comparison.py \
    "$LOG_DIR" results/phase3/comparison_summary.csv --labels "${LABELS[@]}"
if python3 -c 'import matplotlib' 2>/dev/null; then
    python3 scripts/phase3/plot_comparison.py results/phase3/comparison_summary.csv plots/phase3_comparison.png
else
    echo "matplotlib is not installed, so the plot was skipped. The CSV has all the numbers."
fi
echo "Completed. Review results/phase3/comparison_summary.csv and results/phase3/verification.txt"
