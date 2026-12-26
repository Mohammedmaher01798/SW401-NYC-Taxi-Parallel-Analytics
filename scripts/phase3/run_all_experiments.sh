#!/usr/bin/env bash
# Run every Phase 3 experiment and pack the evidence into phase3_results.tar.gz.
#
# Usage: bash scripts/phase3/run_all_experiments.sh
#
# If something stops it, fix the problem and run it again: finished steps are skipped.
# To repeat one step, delete its file in results/phase3/.done first.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/common.sh"
cd "$ROOT"

for tool in docker g++ mpicxx mpirun python3; do
    command -v "$tool" >/dev/null 2>&1 || die "missing required tool: $tool"
done
for file in data/sample_100mb.csv data/sample_500mb.csv data/clean_full.csv; do
    [[ -f "$file" ]] || die "missing dataset: $file"
    [[ ! -L "$file" ]] || die "$file is a symbolic link; Docker cannot follow it. Copy the real file instead."
done

bash scripts/phase3/start_cluster.sh
DONE="results/phase3/.done"
mkdir -p "$DONE"

{
    uname -a
    echo "cpu: $(sed -n 's/^model name[[:space:]]*: //p' /proc/cpuinfo | head -n1), $(nproc) logical CPUs"
    free -h
    g++ --version | head -n1
    mpirun --version | head -n1
    docker --version
} > results/phase3/environment.txt

step() {
    local name="$1"; shift
    if [[ -f "$DONE/$name" ]]; then
        echo ">>> $name: already done, skipped"
        return
    fi
    echo ">>> $name: started at $(date '+%H:%M:%S')"
    "$@" 2>&1 | tee "results/phase3/${name}.log"
    touch "$DONE/$name"
    echo ">>> $name: finished at $(date '+%H:%M:%S')"
}

threads_model() {
    local file
    for file in data/sample_100mb.csv data/sample_500mb.csv data/clean_full.csv; do
        bash scripts/phase3/run_threads_model.sh "$file" 4 5
    done
}

step 1_local_tests bash scripts/phase3/run_local_tests.sh
step 2_std_threads threads_model
step 3_comparison bash scripts/phase3/run_comparison.sh
step 4_combiner bash scripts/phase3/run_combiner_experiment.sh
step 5_replication bash scripts/phase3/run_replication_experiment.sh
step 6_failure bash scripts/phase3/run_failure_experiment.sh

PACK=(results/phase3)
for plot in plots/phase3_comparison.png plots/phase3_failure_timeline.png; do
    [[ ! -f "$plot" ]] || PACK+=("$plot")
done
tar -czf phase3_results.tar.gz "${PACK[@]}"
echo "All Phase 3 experiments finished. Send back: $ROOT/phase3_results.tar.gz"
