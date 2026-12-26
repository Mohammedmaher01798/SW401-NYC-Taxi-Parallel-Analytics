#!/usr/bin/env bash
# Save the DataNode report and the block report of one HDFS path.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/common.sh"
HDFS_FILE="${1:-}"
LABEL="${2:-hdfs_state}"
OUT="${3:-$ROOT/results/phase3/hdfs_state}"

if [[ -z "$HDFS_FILE" ]]; then
    echo "Usage: $0 HDFS_FILE_PATH [LABEL] [OUTPUT_DIR]" >&2
    exit 2
fi

require_cluster
mkdir -p "$OUT"
in_namenode hdfs dfsadmin -report > "$OUT/${LABEL}_dfsadmin_report.txt" 2>&1
# fsck exits non-zero when blocks are missing; the report is still what we want to keep.
in_namenode hdfs fsck "$HDFS_FILE" -files -blocks -locations > "$OUT/${LABEL}_fsck.txt" 2>&1 || true
echo "Saved ${LABEL}_dfsadmin_report.txt and ${LABEL}_fsck.txt in $OUT"
