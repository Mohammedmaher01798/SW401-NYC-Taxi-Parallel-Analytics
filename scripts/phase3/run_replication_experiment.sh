#!/usr/bin/env bash
# HDFS inspection: upload one file, then change its replication factor (2 -> 3 -> 1 -> 2)
# and record blocks, replicas, DataNodes and space used after each change.
#
# Usage: bash scripts/phase3/run_replication_experiment.sh [data/clean_full.csv]
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/common.sh"
cd "$ROOT"
DATASET="${1:-data/clean_full.csv}"
OUT="results/phase3/replication_experiment"
HDFS_DIR="/user/taxi/phase3/replication_test"
HDFS_FILE="$HDFS_DIR/$(basename "$DATASET")"

[[ -f "$DATASET" ]] || die "missing dataset: $DATASET"
require_cluster
prepare_output_dirs
mkdir -p "$OUT"

cleanup() { in_namenode hdfs dfs -rm -r -f -skipTrash "$HDFS_DIR" >/dev/null 2>&1 || true; }
trap cleanup EXIT
cleanup
in_namenode hdfs dfsadmin -safemode wait
in_namenode hdfs dfs -mkdir -p "$HDFS_DIR"
echo "Uploading $DATASET ..."
in_namenode hdfs dfs -put "/workspace/$DATASET" "$HDFS_DIR/"

SUMMARY="$OUT/replication_summary.csv"
echo "step,replication_factor,file_bytes,blocks,average_replication,datanodes_holding_blocks,space_used_bytes,status" > "$SUMMARY"
step=0
for factor in 2 3 1 2; do
    step=$((step + 1))
    echo "Setting replication factor to $factor ..."
    in_namenode hdfs dfs -setrep -w "$factor" "$HDFS_FILE" > "$OUT/step${step}_setrep_${factor}.txt" 2>&1
    fsck="$OUT/step${step}_replication_${factor}_fsck.txt"
    # Removing extra replicas is asynchronous, so wait until fsck sees the requested number.
    for _ in $(seq 1 30); do
        in_namenode hdfs fsck "$HDFS_FILE" -files -blocks -locations > "$fsck" 2>&1 || true
        average="$(sed -n 's/.*Average block replication:[[:space:]]*\([0-9.]*\).*/\1/p' "$fsck")"
        [[ "$average" == "$factor.0" ]] && break
        sleep 2
    done
    blocks="$(sed -n 's/.*Total blocks (validated):[[:space:]]*\([0-9]*\).*/\1/p' "$fsck")"
    nodes="$(grep -o 'DatanodeInfoWithStorage\[[0-9.]*:[0-9]*' "$fsck" | sort -u | wc -l)"
    status="$(sed -n 's/^Status: \([A-Z]*\).*/\1/p' "$fsck")"
    read -r bytes used _ < <(in_namenode hdfs dfs -du -s "$HDFS_FILE" 2>/dev/null | tail -n1)
    echo "$step,$factor,$bytes,$blocks,$average,$nodes,$used,$status" >> "$SUMMARY"
done

echo "REPLICATION_CSV,$SUMMARY"
cat "$SUMMARY"
