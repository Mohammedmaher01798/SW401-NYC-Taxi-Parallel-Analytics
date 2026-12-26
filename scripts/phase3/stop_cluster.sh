#!/usr/bin/env bash
# Stop the cluster. HDFS data is kept; pass --remove to delete the containers and HDFS volumes.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/common.sh"
if [[ "${1:-}" == "--remove" ]]; then
    "${COMPOSE[@]}" down -v
else
    "${COMPOSE[@]}" stop
fi
