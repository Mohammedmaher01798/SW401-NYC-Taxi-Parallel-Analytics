#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
COMPOSE_DIR="$ROOT/docker/phase3"
COMPOSE=(docker compose -f "$COMPOSE_DIR/docker-compose.yml" --project-directory "$COMPOSE_DIR")

command -v docker >/dev/null 2>&1 || { echo "ERROR: Docker is not installed in this Linux environment." >&2; exit 1; }
docker compose version >/dev/null 2>&1 || { echo "ERROR: Docker Compose plugin is unavailable." >&2; exit 1; }

"${COMPOSE[@]}" up -d --build

echo "Waiting for the NameNode and all three workers to register..."
for attempt in $(seq 1 60); do
    report="$("${COMPOSE[@]}" exec -T namenode hdfs dfsadmin -report 2>/dev/null || true)"
    live="$(printf '%s\n' "$report" | sed -n 's/^Live datanodes (\([0-9][0-9]*\)).*/\1/p' | head -n1)"
    if [[ "${live:-0}" == "3" ]]; then
        break
    fi
    sleep 5
done

if [[ "${live:-0}" != "3" ]]; then
    echo "ERROR: expected 3 live DataNodes; current report follows:" >&2
    "${COMPOSE[@]}" exec -T namenode hdfs dfsadmin -report || true
    exit 1
fi

"${COMPOSE[@]}" exec -T namenode hdfs dfs -mkdir -p /user/taxi/phase3
printf '\nHadoop cluster is ready.\n'
printf 'NameNode UI:       http://localhost:9870\n'
printf 'YARN Resource UI:  http://localhost:8088\n'
printf 'Live DataNodes:    %s\n' "$live"
