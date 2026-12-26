#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/common.sh"

command -v docker >/dev/null 2>&1 || die "Docker is not installed in this Linux environment."
docker compose version >/dev/null 2>&1 || die "Docker Compose plugin is unavailable."
docker info >/dev/null 2>&1 || die "cannot reach the Docker daemon. Start it (sudo systemctl start docker) or run this script with sudo."

prepare_output_dirs
"${COMPOSE[@]}" up -d --build

echo "Waiting for the NameNode and all three workers to register..."
if ! wait_for_workers 3; then
    "${COMPOSE[@]}" ps -a >&2
    "${COMPOSE[@]}" logs --tail 30 namenode >&2
    exit 1
fi

# After a restart the NameNode stays read-only until the DataNodes report their blocks.
in_namenode hdfs dfsadmin -safemode wait
in_namenode hdfs dfs -mkdir -p /user/taxi/phase3
printf '\nHadoop cluster is ready.\n'
printf 'NameNode UI:       http://localhost:9870\n'
printf 'YARN Resource UI:  http://localhost:8088\n'
printf 'Live workers:      3 (DataNode + NodeManager each)\n'
