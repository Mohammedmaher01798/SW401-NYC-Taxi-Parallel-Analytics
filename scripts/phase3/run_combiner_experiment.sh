#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/common.sh"
cd "$ROOT"
DATASET="${1:-data/sample_100mb.csv}"
LABEL="$(basename "$DATASET" .csv)"
OUT="results/phase3/combiner_experiment"

[[ -f "$DATASET" ]] || die "missing dataset: $DATASET"
require_cluster
prepare_output_dirs
mkdir -p "$OUT"

echo "Running without the combiner..."
bash scripts/phase3/run_hadoop.sh "$DATASET" "${LABEL}_combiner_off" no clean > "$OUT/without_combiner.log" 2>&1 ||
    die "run without combiner failed; see $OUT/without_combiner.log"
echo "Running with the combiner..."
bash scripts/phase3/run_hadoop.sh "$DATASET" "${LABEL}_combiner_on" yes clean > "$OUT/with_combiner.log" 2>&1 ||
    die "run with combiner failed; see $OUT/with_combiner.log"

NO_RESULT="$(sed -n 's/^HADOOP_RESULT_CSV,//p' "$OUT/without_combiner.log" | tail -n1)"
YES_RESULT="$(sed -n 's/^HADOOP_RESULT_CSV,//p' "$OUT/with_combiner.log" | tail -n1)"
[[ -n "$NO_RESULT" && -n "$YES_RESULT" ]] || die "could not find both result CSV paths. Inspect logs in $OUT"

python3 scripts/phase3/verify_results.py "$NO_RESULT" "$YES_RESULT" --label combiner_off_vs_on |
    tee "$OUT/verification.txt"
python3 scripts/phase3/extract_combiner_counters.py \
    "$OUT/without_combiner.log" "$OUT/with_combiner.log" "$OUT/combiner_counters.csv"
cat "$OUT/combiner_counters.csv"
