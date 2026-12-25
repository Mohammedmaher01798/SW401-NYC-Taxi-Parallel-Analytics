#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
COMPOSE_DIR="$ROOT/docker/phase3"
HDFS_FILE="${1:-}"
LABEL="${2:-hdfs_state}"

if [[ -z "$HDFS_FILE" ]]; then
    echo "Usage: $0 HDFS_FILE_PATH LABEL" >&2
    exit 2
fi

OUT="$ROOT/results/phase3/hdfs_state"
mkdir -p "$OUT"

docker compose -f "$COMPOSE_DIR/docker-compose.yml" --project-directory "$COMPOSE_DIR" \
    exec -T namenode bash -lc \
    "hdfs dfsadmin -report > /workspace/results/phase3/hdfs_state/${LABEL}_dfsadmin_report.txt && hdfs fsck '$HDFS_FILE' -files -blocks -locations > /workspace/results/phase3/hdfs_state/${LABEL}_fsck.txt 2>&1"

echo "Saved HDFS state reports under results/phase3/hdfs_state/"
