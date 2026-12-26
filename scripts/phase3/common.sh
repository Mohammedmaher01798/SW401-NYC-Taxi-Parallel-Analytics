#!/usr/bin/env bash
# Shared helpers for the Phase 3 host-side scripts. Source this file; do not run it.

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
COMPOSE_DIR="$ROOT/docker/phase3"
COMPOSE=(docker compose -f "$COMPOSE_DIR/docker-compose.yml" --project-directory "$COMPOSE_DIR")

die() { echo "ERROR: $*" >&2; exit 1; }

# The Hadoop container runs as its own user (uid 1001), so on a Linux host it can
# only write to the mounted repository where we explicitly allow it.
prepare_output_dirs() {
    local dir
    for dir in "$ROOT/results/phase3" "$ROOT/bin/phase3"; do
        mkdir -p "$dir"
        chmod 777 "$dir" 2>/dev/null || true
        [[ -w "$dir" ]] || die "cannot write to $dir. Run: sudo chmod 777 '$dir'"
    done
}

# Run a command inside the NameNode container.
in_namenode() { "${COMPOSE[@]}" exec -T namenode "$@"; }

require_cluster() {
    "${COMPOSE[@]}" ps --status running --services 2>/dev/null | grep -qx namenode ||
        die "the cluster is not running. Start it first: bash scripts/phase3/start_cluster.sh"
}

live_datanodes() {
    in_namenode hdfs dfsadmin -report 2>/dev/null |
        sed -n 's/^Live datanodes (\([0-9][0-9]*\)).*/\1/p' | head -n1
}

running_nodemanagers() {
    in_namenode yarn node -list 2>/dev/null | grep -c 'RUNNING' || true
}

# wait_for_workers COUNT: wait until COUNT DataNodes and NodeManagers are registered.
wait_for_workers() {
    local want="$1" live=0 nms=0
    for _ in $(seq 1 60); do
        live="$(live_datanodes || true)"
        nms="$(running_nodemanagers || true)"
        [[ "${live:-0}" == "$want" && "${nms:-0}" == "$want" ]] && return 0
        sleep 3
    done
    echo "ERROR: expected $want workers; found ${live:-0} DataNodes and ${nms:-0} NodeManagers" >&2
    return 1
}
