#!/usr/bin/env bash
set -euo pipefail

# This script runs INSIDE the NameNode container. The repository is mounted at /workspace.
# Paths printed at the end are relative to the repository, so the host scripts can use them too.
ROOT="/workspace"
DATASET_REL="${1:-data/sample_100mb.csv}"
LABEL="${2:-sample_100mb}"
COMBINER_MODE="${3:-yes}"
HDFS_RETENTION="${4:-keep}"
DELAY_EVERY="${PHASE3_DELAY_EVERY:-0}"
DELAY_MS="${PHASE3_DELAY_MS:-0}"

case "$COMBINER_MODE" in
  yes|no) ;;
  *) echo "Usage: run_hadoop_container.sh DATASET_REL LABEL yes|no [keep|clean]" >&2; exit 2 ;;
esac
case "$HDFS_RETENTION" in
  keep|clean) ;;
  *) echo "HDFS retention must be keep or clean" >&2; exit 2 ;;
esac

DATASET="$ROOT/$DATASET_REL"
if [[ ! -f "$DATASET" ]]; then
    echo "ERROR: dataset not found inside /workspace: $DATASET_REL" >&2
    exit 1
fi

RUN_ID="$(date +%Y%m%d_%H%M%S_%N)_${LABEL}"
RUN_DIR="$ROOT/results/phase3/$RUN_ID"
BIN_DIR="$ROOT/bin/phase3"
mkdir -p "$RUN_DIR" "$BIN_DIR"
# Let the host user manage files created by the container user.
umask 000
chmod 777 "$RUN_DIR"

STREAMING_JAR="$(find "$HADOOP_HOME/share/hadoop/tools/lib" -maxdepth 1 -type f -name 'hadoop-streaming-*.jar' | sort | tail -n1)"
if [[ -z "$STREAMING_JAR" ]]; then
    echo "ERROR: Hadoop Streaming JAR was not found under $HADOOP_HOME/share/hadoop/tools/lib" >&2
    exit 1
fi

printf 'PHASE3_RUN_ID,%s\n' "$RUN_ID"
printf 'DATASET,%s\n' "$DATASET_REL"
printf 'COMBINER,%s\n' "$COMBINER_MODE"
printf 'HDFS_RETENTION,%s\n' "$HDFS_RETENTION"
printf 'HADOOP_VERSION,%s\n' "$(hadoop version | head -n1)"

# Compile inside the Hadoop image so Streaming executes Linux binaries built for
# the same container operating system and C/C++ runtime.
g++ -O3 -std=c++17 -Wall -Wextra "$ROOT/src/phase3/aggregate_mapper.cpp" -o "$BIN_DIR/aggregate_mapper"
g++ -O3 -std=c++17 -Wall -Wextra "$ROOT/src/phase3/aggregate_combiner.cpp" -o "$BIN_DIR/aggregate_combiner"
g++ -O3 -std=c++17 -Wall -Wextra "$ROOT/src/phase3/aggregate_reducer.cpp" -o "$BIN_DIR/aggregate_reducer"
g++ -O3 -std=c++17 -Wall -Wextra "$ROOT/src/phase3/anomaly_mapper.cpp" -o "$BIN_DIR/anomaly_mapper"
g++ -O3 -std=c++17 -Wall -Wextra "$ROOT/src/phase3/count_reducer.cpp" -o "$BIN_DIR/count_reducer"

HDFS_BASE="/user/taxi/phase3/$RUN_ID"
HDFS_INPUT="$HDFS_BASE/input"
JOB1_OUT="$HDFS_BASE/job1_aggregates"
JOB2_OUT="$HDFS_BASE/job2_anomalies"
HDFS_FILE="$HDFS_INPUT/$(basename "$DATASET")"

# A freshly restarted NameNode is read-only until the DataNodes report their blocks.
hdfs dfsadmin -safemode wait

# Confirm that all three DataNodes are registered before uploading/processing.
LIVE="$(hdfs dfsadmin -report 2>/dev/null | sed -n 's/^Live datanodes (\([0-9][0-9]*\)).*/\1/p' | head -n1)"
if [[ "${LIVE:-0}" != "3" ]]; then
    echo "ERROR: expected 3 live DataNodes; found ${LIVE:-0}. Start the cluster first." >&2
    exit 1
fi

UPLOAD_START_NS="$(python3 -c 'import time; print(time.time_ns())')"
hdfs dfs -mkdir -p "$HDFS_INPUT"
hdfs dfs -put "$DATASET" "$HDFS_INPUT/"
hdfs dfs -setrep -w 2 "$HDFS_FILE"
hdfs fsck "$HDFS_FILE" -files -blocks -locations > "$RUN_DIR/fsck_input.txt" 2>&1 || true
UPLOAD_END_NS="$(python3 -c 'import time; print(time.time_ns())')"
UPLOAD_SECONDS="$(python3 - "$UPLOAD_START_NS" "$UPLOAD_END_NS" <<'PY'
import sys
print(f"{(int(sys.argv[2]) - int(sys.argv[1])) / 1_000_000_000:.6f}")
PY
)"

START_NS="$(python3 -c 'import time; print(time.time_ns())')"

JOB1_ARGS=(
    -D mapreduce.job.name="SW401-Phase3-Aggregation-$RUN_ID"
    -D mapreduce.job.reduces=3
    -D mapreduce.input.fileinputformat.split.maxsize=67108864
    -D mapreduce.map.output.compress=true
    -D mapreduce.jobhistory.jhist.format=json
    -files "$BIN_DIR/aggregate_mapper,$BIN_DIR/aggregate_combiner,$BIN_DIR/aggregate_reducer"
    -input "$HDFS_INPUT"
    -output "$JOB1_OUT"
    -mapper ./aggregate_mapper
    -reducer ./aggregate_reducer
    -cmdenv "PHASE3_DELAY_EVERY=$DELAY_EVERY"
    -cmdenv "PHASE3_DELAY_MS=$DELAY_MS"
)
if [[ "$COMBINER_MODE" == "yes" ]]; then
    JOB1_ARGS+=( -combiner ./aggregate_combiner )
fi

printf '\n===== JOB 1: ZONE/HOUR AGGREGATION =====\n'
if ! hadoop jar "$STREAMING_JAR" "${JOB1_ARGS[@]}" 2>&1 | tee "$RUN_DIR/job1.log"; then
    echo "ERROR: Job 1 failed. See $RUN_DIR/job1.log" >&2
    exit 1
fi

hdfs dfs -cat "$JOB1_OUT"/part-* > "$RUN_DIR/job1_aggregates.tsv"
python3 "$ROOT/scripts/phase3/prepare_thresholds.py" \
    "$RUN_DIR/job1_aggregates.tsv" "$RUN_DIR/thresholds.tsv"

JOB2_ARGS=(
    -D mapreduce.job.name="SW401-Phase3-Anomaly-Count-$RUN_ID"
    -D mapreduce.job.reduces=3
    -D mapreduce.input.fileinputformat.split.maxsize=67108864
    -D mapreduce.map.output.compress=true
    -D mapreduce.jobhistory.jhist.format=json
    -files "$BIN_DIR/anomaly_mapper,$BIN_DIR/count_reducer,$RUN_DIR/thresholds.tsv#thresholds.tsv"
    -input "$HDFS_INPUT"
    -output "$JOB2_OUT"
    -mapper "./anomaly_mapper thresholds.tsv"
    -reducer ./count_reducer
    -combiner ./count_reducer
)

printf '\n===== JOB 2: STATISTICAL ANOMALY COUNTS =====\n'
if ! hadoop jar "$STREAMING_JAR" "${JOB2_ARGS[@]}" 2>&1 | tee "$RUN_DIR/job2.log"; then
    echo "ERROR: Job 2 failed. See $RUN_DIR/job2.log" >&2
    exit 1
fi

hdfs dfs -cat "$JOB2_OUT"/part-* > "$RUN_DIR/job2_anomalies.tsv"

# Stop the measured pipeline timer after Job 2 output is retrieved. HDFS fsck
# and local CSV formatting are recorded separately, not charged to Hadoop time.
END_NS="$(python3 -c 'import time; print(time.time_ns())')"
ELAPSED="$(python3 - "$START_NS" "$END_NS" <<'PY'
import sys
print(f"{(int(sys.argv[2]) - int(sys.argv[1])) / 1_000_000_000:.6f}")
PY
)"

hdfs fsck "$HDFS_FILE" -files -blocks -locations > "$RUN_DIR/fsck_after_job.txt" 2>&1 || true
python3 "$ROOT/scripts/phase3/merge_results.py" \
    "$RUN_DIR/job1_aggregates.tsv" \
    "$RUN_DIR/job2_anomalies.tsv" \
    "$RUN_DIR/hadoop_results.csv" \
    --summary "$RUN_DIR/hadoop_summary.txt"
DATA_BYTES="$(stat -c '%s' "$DATASET")"

cat > "$RUN_DIR/run_metadata.txt" <<META
run_id=$RUN_ID
dataset=$DATASET_REL
dataset_bytes=$DATA_BYTES
hdfs_upload_seconds=$UPLOAD_SECONDS
combiner=$COMBINER_MODE
hdfs_retention=$HDFS_RETENTION
hdfs_input=$HDFS_INPUT
job1_output=$JOB1_OUT
job2_output=$JOB2_OUT
pipeline_seconds=$ELAPSED
hadoop_version=$(hadoop version | head -n1)
META

if [[ "$HDFS_RETENTION" == "clean" ]]; then
    hdfs dfs -rm -r -skipTrash "$HDFS_BASE" >/dev/null
    printf 'HDFS_RUN_DATA_CLEANED,%s\n' "$HDFS_BASE"
fi

printf '\nHDFS_UPLOAD_SECONDS,%s\n' "$UPLOAD_SECONDS"
printf 'HADOOP_PIPELINE_SECONDS,%s\n' "$ELAPSED"
printf 'DATASET_BYTES,%s\n' "$DATA_BYTES"
printf 'HADOOP_RESULT_CSV,%s\n' "${RUN_DIR#"$ROOT"/}/hadoop_results.csv"
printf 'HADOOP_SUMMARY_FILE,%s\n' "${RUN_DIR#"$ROOT"/}/hadoop_summary.txt"
printf 'HADOOP_RUN_DIRECTORY,%s\n' "${RUN_DIR#"$ROOT"/}"
cat "$RUN_DIR/hadoop_summary.txt"
