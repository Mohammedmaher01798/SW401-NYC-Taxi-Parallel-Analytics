#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/common.sh"
DATASET_REL="${1:-data/sample_100mb.csv}"
LABEL="${2:-sample_100mb}"
COMBINER_MODE="${3:-yes}"
HDFS_RETENTION="${4:-keep}"

case "$COMBINER_MODE" in yes|no) ;; *) echo "Usage: $0 DATASET_REL LABEL yes|no [keep|clean]" >&2; exit 2 ;; esac
case "$HDFS_RETENTION" in keep|clean) ;; *) echo "HDFS retention must be keep or clean" >&2; exit 2 ;; esac

require_cluster
prepare_output_dirs

"${COMPOSE[@]}" exec -T \
    -e "PHASE3_DELAY_EVERY=${PHASE3_DELAY_EVERY:-0}" \
    -e "PHASE3_DELAY_MS=${PHASE3_DELAY_MS:-0}" \
    namenode bash -lc \
    "cd /workspace && bash scripts/phase3/run_hadoop_container.sh '$DATASET_REL' '$LABEL' '$COMBINER_MODE' '$HDFS_RETENTION'"
