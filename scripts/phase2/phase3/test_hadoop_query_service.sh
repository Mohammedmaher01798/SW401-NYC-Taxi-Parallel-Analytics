#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BIN="$ROOT/bin/phase3/hadoop_query_client"

if [[ ! -x "$BIN" ]]; then
    echo "Query client is not compiled. Start the service once with:" >&2
    echo "  bash scripts/phase3/run_hadoop_query_service.sh <hadoop_results.csv> [port]" >&2
    exit 1
fi

if [[ $# -lt 3 ]]; then
    echo "Usage: $0 <host> <port> <PING|SUMMARY|GET zone hour>" >&2
    exit 2
fi

HOST="$1"
PORT="$2"
shift 2
exec "$BIN" "$HOST" "$PORT" "$@"
