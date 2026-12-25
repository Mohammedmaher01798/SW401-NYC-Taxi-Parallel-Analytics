#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
COMPOSE_DIR="$ROOT/docker/phase3"
COMPOSE=(docker compose -f "$COMPOSE_DIR/docker-compose.yml" --project-directory "$COMPOSE_DIR")
DATASET_REL="${1:-data/sample_100mb.csv}"
LABEL="${2:-sample_100mb}"
COMBINER_MODE="${3:-yes}"
HDFS_RETENTION="${4:-keep}"

case "$COMBINER_MODE" in yes|no) ;; *) echo "Usage: $0 DATASET_REL LABEL yes|no [keep|clean]" >&2; exit 2 ;; esac
case "$HDFS_RETENTION" in keep|clean) ;; *) echo "HDFS retention must be keep or clean" >&2; exit 2 ;; esac

if ! "${COMPOSE[@]}" ps --status running --services | grep -qx namenode; then
    echo "ERROR: NameNode container is not running. Start the cluster first:" >&2
    echo "  bash scripts/phase3/start_cluster.sh" >&2
    exit 1
fi

"${COMPOSE[@]}" exec -T \
    -e "PHASE3_DELAY_EVERY=${PHASE3_DELAY_EVERY:-0}" \
    -e "PHASE3_DELAY_MS=${PHASE3_DELAY_MS:-0}" \
    namenode bash -lc \
    "cd /workspace && bash scripts/phase3/run_hadoop_container.sh '$DATASET_REL' '$LABEL' '$COMBINER_MODE' '$HDFS_RETENTION'"
