#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
COMPOSE_DIR="$ROOT/docker/phase3"
WORKER="${1:-}"

case "$WORKER" in
  worker1|worker2|worker3) ;;
  *) echo "Usage: $0 worker1|worker2|worker3" >&2; exit 2 ;;
esac

docker compose -f "$COMPOSE_DIR/docker-compose.yml" --project-directory "$COMPOSE_DIR" start "$WORKER"
echo "Started $WORKER. Wait for its DataNode and NodeManager to re-register."
