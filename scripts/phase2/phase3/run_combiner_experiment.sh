#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$ROOT"
DATASET="${1:-data/sample_100mb.csv}"
LABEL="$(basename "$DATASET" .csv)"
OUT="$ROOT/results/phase3/combiner_experiment"
mkdir -p "$OUT"

[[ -f "$DATASET" ]] || { echo "ERROR: missing dataset: $DATASET" >&2; exit 1; }

bash scripts/phase3/run_hadoop.sh "$DATASET" "${LABEL}_combiner_off" no clean > "$OUT/without_combiner.log" 2>&1
bash scripts/phase3/run_hadoop.sh "$DATASET" "${LABEL}_combiner_on" yes clean > "$OUT/with_combiner.log" 2>&1

NO_RESULT="$(sed -n 's/^HADOOP_RESULT_CSV,//p' "$OUT/without_combiner.log" | tail -n1)"
YES_RESULT="$(sed -n 's/^HADOOP_RESULT_CSV,//p' "$OUT/with_combiner.log" | tail -n1)"

if [[ -z "$NO_RESULT" || -z "$YES_RESULT" ]]; then
    echo "ERROR: could not find both result CSV paths. Inspect logs in $OUT" >&2
    exit 1
fi

python3 scripts/phase3/verify_results.py "$NO_RESULT" "$YES_RESULT" --label combiner_off_vs_on
python3 scripts/phase3/extract_combiner_counters.py \
    "$OUT/without_combiner.log" "$OUT/with_combiner.log" "$OUT/combiner_counters.csv"

echo "Combiner experiment complete. Save both logs and combiner_counters.csv for the report."
