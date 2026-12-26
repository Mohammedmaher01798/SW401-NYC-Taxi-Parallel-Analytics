#!/usr/bin/env bash
# Failure experiment: stop one worker (DataNode + NodeManager) while Job 1 is running, check that
# the job still finishes with the correct result, and record how HDFS re-replicates the lost blocks.
#
# Usage: bash scripts/phase3/run_failure_experiment.sh [data/clean_full.csv] [worker1|worker2|worker3]
#
# Without a worker name the script avoids the one running the ApplicationMaster and picks the
# remaining worker that holds the most input blocks, so both recoveries can be observed.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/common.sh"
cd "$ROOT"
DATASET="${1:-data/clean_full.csv}"
WORKER="${2:-}"
OUT="results/phase3/failure_experiment"
LOG="$OUT/hadoop_run.log"
TIMELINE="$OUT/timeline.csv"

[[ -f "$DATASET" ]] || die "missing dataset: $DATASET"
case "$WORKER" in ""|worker1|worker2|worker3) ;; *) die "unknown worker: $WORKER" ;; esac
require_cluster
prepare_output_dirs
wait_for_workers 3
rm -rf "$OUT"
mkdir -p "$OUT"

# A small mapper delay keeps Job 1 busy long enough to stop a worker. Normal runs never use it,
# so the times of this experiment must not be used in the performance table.
export PHASE3_DELAY_EVERY="${PHASE3_DELAY_EVERY:-5000}" PHASE3_DELAY_MS="${PHASE3_DELAY_MS:-50}"

START=$SECONDS
echo "elapsed_s,event,live_datanodes,under_replicated_blocks,average_replication" > "$TIMELINE"
snapshot() {
    local report live under average
    report="$(in_namenode hdfs fsck "$HDFS_FILE" 2>/dev/null || true)"
    live="$(live_datanodes || true)"
    under="$(sed -n 's/.*Under-replicated blocks:[[:space:]]*\([0-9]*\).*/\1/p' <<< "$report" | head -n1)"
    average="$(sed -n 's/.*Average block replication:[[:space:]]*\([0-9.]*\).*/\1/p' <<< "$report" | head -n1)"
    echo "$((SECONDS - START)),$1,${live:-?},${under:-?},${average:-?}" | tee -a "$TIMELINE"
}

RESTORE=""
on_exit() {
    [[ -z "$RESTORE" ]] || "${COMPOSE[@]}" start "$RESTORE" >/dev/null 2>&1 || true
}
trap on_exit EXIT

echo "Starting the Hadoop job on $DATASET (log: $LOG)..."
bash scripts/phase3/run_hadoop.sh "$DATASET" failure_test yes keep > "$LOG" 2>&1 &
JOB_PID=$!

# Wait until the map phase is really running.
until grep -qE ' map ([5-9]|[1-9][0-9])% reduce' "$LOG"; do
    kill -0 "$JOB_PID" 2>/dev/null || die "the Hadoop job ended before a worker could be stopped; see $LOG"
    sleep 1
done
! grep -q ' map 100%' "$LOG" || die "the map phase finished too early; raise PHASE3_DELAY_MS and retry"

RUN_ID="$(sed -n 's/^PHASE3_RUN_ID,//p' "$LOG")"
APP_ID="$(grep -oE 'application_[0-9]+_[0-9]+' "$LOG" | head -n1)"
HDFS_FILE="/user/taxi/phase3/$RUN_ID/input/$(basename "$DATASET")"

in_namenode yarn node -list -all 2>/dev/null > "$OUT/yarn_nodes_before.txt" || true
bash scripts/phase3/capture_hdfs_state.sh "$HDFS_FILE" 1_before_failure "$ROOT/$OUT"
snapshot before_failure

# Number of input-block replicas stored on a worker, from the reports just saved.
blocks_on() {
    local ip
    ip="$(grep -B1 "^Hostname: $1\$" "$OUT/1_before_failure_dfsadmin_report.txt" | sed -n 's/^Name: \([0-9.]*\):.*/\1/p')"
    grep -oF "DatanodeInfoWithStorage[$ip:" "$OUT/1_before_failure_fsck.txt" | wc -l
}

if [[ -z "$WORKER" ]]; then
    AM_CONTAINER="$(in_namenode yarn applicationattempt -list "$APP_ID" 2>/dev/null | grep -oE 'container_[0-9_]+' | tail -n1 || true)"
    AM_HOST="$(in_namenode yarn container -status "$AM_CONTAINER" 2>/dev/null | grep -oE 'worker[123]' | head -n1 || true)"
    most=-1
    for candidate in worker1 worker2 worker3; do
        [[ "$candidate" != "$AM_HOST" ]] || continue
        count="$(blocks_on "$candidate" || true)"
        if (( count > most )); then most="$count"; WORKER="$candidate"; fi
    done
    echo "ApplicationMaster runs on ${AM_HOST:-unknown}; stopping $WORKER, which holds $most input block replicas"
fi
kill -0 "$JOB_PID" 2>/dev/null || die "the job finished before a worker could be stopped; raise PHASE3_DELAY_MS and retry"

RESTORE="$WORKER"
bash scripts/phase3/stop_worker.sh "$WORKER"
snapshot "stopped_$WORKER"

job_status=0
captured_loss=no
while kill -0 "$JOB_PID" 2>/dev/null; do
    snapshot job_running
    if [[ "$captured_loss" == no && "$(tail -n1 "$TIMELINE" | cut -d, -f3)" == 2 ]]; then
        bash scripts/phase3/capture_hdfs_state.sh "$HDFS_FILE" 2_worker_dead "$ROOT/$OUT"
        in_namenode yarn node -list -all 2>/dev/null > "$OUT/yarn_nodes_during.txt" || true
        captured_loss=yes
    fi
    sleep 3
done
wait "$JOB_PID" || job_status=$?
snapshot job_finished
bash scripts/phase3/capture_hdfs_state.sh "$HDFS_FILE" 3_after_job "$ROOT/$OUT"

echo "Restarting $WORKER ..."
bash scripts/phase3/start_worker.sh "$WORKER"
RESTORE=""
wait_for_workers 3
snapshot worker_restarted
bash scripts/phase3/capture_hdfs_state.sh "$HDFS_FILE" 4_worker_restarted "$ROOT/$OUT"

[[ "$job_status" -eq 0 ]] || die "the Hadoop job failed (exit $job_status); see $LOG"

# The job history file records every task attempt, including the ones lost with the worker.
in_namenode bash -c 'hdfs dfs -cat "/tmp/hadoop-yarn/staging/history/done*/*/${1}-*.jhist"' \
    _ "${APP_ID/application/job}" > "$OUT/job1.jhist" 2>/dev/null || die "could not read the Job 1 history file"

RUN_DIR="$(sed -n 's/^HADOOP_RUN_DIRECTORY,//p' "$LOG" | tail -n1)"
g++ -O3 -fopenmp -std=c++17 src/sequential.cpp -o bin/sequential
bin/sequential "$DATASET" 1 "$OUT/serial_reference.csv" > "$OUT/serial_reference.log"
{
    python3 scripts/phase3/verify_results.py "$RUN_DIR/hadoop_results.csv" "$OUT/serial_reference.csv" --label after_worker_failure_vs_serial
    python3 scripts/phase3/verify_summary.py "$RUN_DIR/hadoop_summary.txt" "$OUT/serial_reference.log" --label after_worker_failure
} | tee "$OUT/verification.txt"

{
    echo "dataset=$DATASET"
    echo "stopped_worker=$WORKER"
    echo "job1=${APP_ID/application/job}"
    python3 scripts/phase3/summarize_failure.py "$OUT"
    sed '/===== JOB 2/,$d' "$LOG" | grep -E '(Failed|Killed|Launched) (map|reduce) tasks=' | sed 's/^[[:space:]]*//' || true
} | tee "$OUT/failure_summary.txt"
python3 scripts/phase3/plot_failure.py "$OUT/attempts.csv" plots/phase3_failure_timeline.png ||
    echo "WARNING: could not draw the attempt timeline (the CSV is still in $OUT)" >&2

in_namenode hdfs dfs -rm -r -f -skipTrash "/user/taxi/phase3/$RUN_ID" >/dev/null 2>&1 || true
echo "Failure experiment complete. Evidence is in $OUT"
