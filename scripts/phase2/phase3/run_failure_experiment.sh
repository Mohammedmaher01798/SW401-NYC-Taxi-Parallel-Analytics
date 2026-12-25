#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$ROOT"
DATASET="${1:-data/clean_full.csv}"

[[ -f "$DATASET" ]] || { echo "ERROR: missing dataset: $DATASET" >&2; exit 1; }

cat <<'MSG'
FAILURE-EXPERIMENT PROCEDURE

This command will start a deliberately slowed Hadoop run in this terminal.
While Job 1 is processing, open a SECOND Ubuntu terminal and run:

    cd ~/projects/SW401-NYC-Taxi-Parallel-Analytics
    bash scripts/phase3/stop_worker.sh worker1

Wait for the Hadoop job to finish or report its task retry. Then restore the worker:

    bash scripts/phase3/start_worker.sh worker1

Do not stop the NameNode or ResourceManager. Keep this terminal open so the
job log and Hadoop task-attempt counters are retained.
MSG

# A small delay per fixed number of input rows keeps mapper tasks alive long enough
# to stop one worker. It is disabled for all normal runs.
PHASE3_DELAY_EVERY=5000 PHASE3_DELAY_MS=150 \
    bash scripts/phase3/run_hadoop.sh "$DATASET" failure_test yes keep
