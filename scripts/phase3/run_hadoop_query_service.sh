#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
RESULTS_ARG="${1:-}"
PORT="${2:-5050}"

if [[ -z "$RESULTS_ARG" ]]; then
    echo "Usage: $0 <path/to/hadoop_results.csv> [port=5050]" >&2
    echo "Example: $0 results/phase3/<run_id>/hadoop_results.csv 5050" >&2
    exit 2
fi

if [[ "$RESULTS_ARG" = /* ]]; then
    RESULTS="$RESULTS_ARG"
else
    RESULTS="$ROOT/$RESULTS_ARG"
fi

if [[ ! -f "$RESULTS" ]]; then
    echo "ERROR: Hadoop result CSV not found: $RESULTS" >&2
    echo "Run a successful Phase 3 Hadoop job first, then locate hadoop_results.csv." >&2
    exit 1
fi

if ! [[ "$PORT" =~ ^[0-9]+$ ]] || (( PORT < 1024 || PORT > 65535 )); then
    echo "ERROR: port must be an integer from 1024 to 65535" >&2
    exit 2
fi

BIN_DIR="$ROOT/bin/phase3"
mkdir -p "$BIN_DIR"

echo "Compiling the Phase 3 Hadoop query server and client..."
g++ -O2 -std=c++17 -Wall -Wextra \
    "$ROOT/src/phase3/hadoop_query_server.cpp" \
    -o "$BIN_DIR/hadoop_query_server"
g++ -O2 -std=c++17 -Wall -Wextra \
    "$ROOT/src/phase3/hadoop_query_client.cpp" \
    -o "$BIN_DIR/hadoop_query_client"

echo "Starting the query service. Keep this terminal open."
echo "CSV: $RESULTS"
echo "Port: $PORT"
echo "In a second Ubuntu terminal, run:"
echo "  $BIN_DIR/hadoop_query_client 127.0.0.1 $PORT PING"
echo "  $BIN_DIR/hadoop_query_client 127.0.0.1 $PORT SUMMARY"
echo "  $BIN_DIR/hadoop_query_client 127.0.0.1 $PORT GET <zone> <hour>"
exec "$BIN_DIR/hadoop_query_server" "$RESULTS" "$PORT"
