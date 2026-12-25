#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$ROOT"
DATASET="${1:-data/sample_100mb.csv}"
THREADS="${2:-4}"
REPS="${3:-3}"
LABEL="$(basename "$DATASET" .csv)"
BIN="$ROOT/bin/phase3/std_thread_analytics"
OUTPUT="$ROOT/results/phase3/${LABEL}_std_thread.csv"

[[ -f "$DATASET" ]] || { echo "ERROR: missing dataset: $DATASET" >&2; exit 1; }
command -v g++ >/dev/null 2>&1 || { echo "ERROR: g++ is not installed" >&2; exit 1; }

mkdir -p "$(dirname "$BIN")" "$ROOT/results/phase3"
g++ -O3 -pthread -std=c++17 -Wall -Wextra \
    src/phase3/std_thread_analytics.cpp -o "$BIN"
"$BIN" "$DATASET" "$THREADS" "$REPS" "$OUTPUT"
echo "STD_THREAD_RESULT_CSV,$OUTPUT"
