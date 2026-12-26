#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/common.sh"
WORKER="${1:-}"

case "$WORKER" in
  worker1|worker2|worker3) ;;
  *) echo "Usage: $0 worker1|worker2|worker3" >&2; exit 2 ;;
esac

"${COMPOSE[@]}" stop "$WORKER"
echo "Stopped $WORKER (its DataNode and NodeManager are both offline)."
