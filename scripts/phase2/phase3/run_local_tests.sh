#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BIN="$ROOT/bin/phase3-local"
OUT="$ROOT/results/phase3/local_test"
DATA="$OUT/test_taxi.csv"

mkdir -p "$BIN" "$OUT"

for tool in g++ python3 sort; do
    command -v "$tool" >/dev/null 2>&1 || {
        echo "ERROR: required command not found: $tool" >&2
        exit 1
    }
done

cd "$ROOT"
g++ -O2 -std=c++17 -Wall -Wextra src/phase3/aggregate_mapper.cpp -o "$BIN/aggregate_mapper"
g++ -O2 -std=c++17 -Wall -Wextra src/phase3/aggregate_combiner.cpp -o "$BIN/aggregate_combiner"
g++ -O2 -std=c++17 -Wall -Wextra src/phase3/aggregate_reducer.cpp -o "$BIN/aggregate_reducer"
g++ -O2 -std=c++17 -Wall -Wextra src/phase3/anomaly_mapper.cpp -o "$BIN/anomaly_mapper"
g++ -O2 -std=c++17 -Wall -Wextra src/phase3/count_reducer.cpp -o "$BIN/count_reducer"
g++ -O2 -pthread -std=c++17 -Wall -Wextra src/phase3/std_thread_analytics.cpp -o "$BIN/std_thread_analytics"

python3 scripts/phase3/generate_test_data.py "$DATA"

# First prove that local MapReduce works without a combiner.
"$BIN/aggregate_mapper" < "$DATA" \
    | LC_ALL=C sort -k1,1 \
    | "$BIN/aggregate_reducer" > "$OUT/aggregates_no_combiner.tsv"

# Repeat with the combiner enabled, matching Hadoop's map -> combine -> reduce flow.
"$BIN/aggregate_mapper" < "$DATA" \
    | LC_ALL=C sort -k1,1 \
    | "$BIN/aggregate_combiner" \
    | LC_ALL=C sort -k1,1 \
    | "$BIN/aggregate_reducer" > "$OUT/aggregates_with_combiner.tsv"

python3 scripts/phase3/prepare_thresholds.py \
    "$OUT/aggregates_with_combiner.tsv" "$OUT/thresholds.tsv"

"$BIN/anomaly_mapper" "$OUT/thresholds.tsv" < "$DATA" \
    | LC_ALL=C sort -k1,1 \
    | "$BIN/count_reducer" > "$OUT/anomalies.tsv"

python3 scripts/phase3/merge_results.py \
    "$OUT/aggregates_with_combiner.tsv" \
    "$OUT/anomalies.tsv" \
    "$OUT/hadoop_results.csv" \
    --summary "$OUT/hadoop_summary.txt"

# Also verify the supplemental C++ std::thread model against the same fixture.
"$BIN/std_thread_analytics" "$DATA" 2 2 "$OUT/std_thread_results.csv"
python3 scripts/phase3/verify_results.py \
    "$OUT/std_thread_results.csv" "$OUT/hadoop_results.csv" --label std_thread_vs_hadoop_local

# The hand-built fixture has 33 trips, one hard anomaly, one z-score anomaly,
# and a maximum fare-per-mile of 200.
grep -q '^total_trips=33$' "$OUT/hadoop_summary.txt"
grep -q '^hard_anomalies=1$' "$OUT/hadoop_summary.txt"
grep -q '^z_anomalies=1$' "$OUT/hadoop_summary.txt"
grep -q '^max_fpm=200' "$OUT/hadoop_summary.txt"

python3 - "$OUT/aggregates_no_combiner.tsv" "$OUT/aggregates_with_combiner.tsv" <<'PY'
import sys
from pathlib import Path

left = Path(sys.argv[1]).read_text(encoding="utf-8").splitlines()
right = Path(sys.argv[2]).read_text(encoding="utf-8").splitlines()
if len(left) != len(right):
    raise SystemExit("FAIL: combiner changed the number of output bins")
for index, (a, b) in enumerate(zip(left, right), start=1):
    ka, va = a.split("\t", 1)
    kb, vb = b.split("\t", 1)
    if ka != kb:
        raise SystemExit(f"FAIL: key differs on line {index}")
    fa, fb = va.split(","), vb.split(",")
    if len(fa) != len(fb):
        raise SystemExit(f"FAIL: fields differ on line {index}")
    for x, y in zip(fa, fb):
        if abs(float(x) - float(y)) > 1e-10 * max(1.0, abs(float(x)), abs(float(y))):
            raise SystemExit(f"FAIL: combiner changed aggregate value on line {index}")
print("LOCAL_COMBINER_CHECK,PASS")
PY

printf '\nLOCAL_PHASE3_TEST,PASS\n'
printf 'Results: %s\n' "$OUT"
cat "$OUT/hadoop_summary.txt"
