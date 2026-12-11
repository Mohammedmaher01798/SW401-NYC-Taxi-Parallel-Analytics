#!/usr/bin/env bash
# Phase 2 (Member B) - communication experiments: ping-pong (latency vs bandwidth) and comm/comp overlap.
#
# Usage (repo root, Linux with MPI):
#   bash scripts/phase2/run_member_b.sh
#   DATA=data/sample_100mb.csv NP=4 bash scripts/phase2/run_member_b.sh
#
# 1. builds ping_pong, member_b_overlap, overlap_benchmark
# 2. ping-pong, 2 ranks, 1 B .. 4 MB, 5 runs per size (median)        -> results/phase2/pingpong_raw.log
# 3. overlap on the real tree reduction (NP ranks, real data, 5 reps)  -> results/phase2/overlap_app_raw.log
#    + checksum check against the Phase 1 reference for that file
# 4. overlap micro-benchmark, 10 MB message, 2 ranks                   -> results/phase2/overlap_bench_raw.log
# 5. summary CSVs: pingpong_summary.csv, overlap_app_summary.csv, overlap_bench_summary.csv
# Plots: python3 scripts/phase2/plot_member_b.py  (needs matplotlib; can be run on any machine)
set -u
cd "$(dirname "$0")/../.."
DATA="${DATA:-data/clean_full.csv}"
NP="${NP:-4}"
REPS="${REPS:-5}"
OUT=results/phase2
mkdir -p bin "$OUT"
LOG="$OUT/member_b_run.log"
: > "$LOG"
say() { echo "$@" | tee -a "$LOG"; }
CORES=$(nproc)
extra=""; [ "$NP" -gt "$CORES" ] && extra="--oversubscribe"

say "== environment =="
{ uname -r; mpicc --version | head -1; mpirun --version | head -1; echo "cores: $CORES"; } 2>&1 | tee -a "$LOG"

say "== build =="
mpicc  -O3 -Wall src/ping_pong.c -o bin/ping_pong 2>&1 | tee -a "$LOG"
mpicxx -O3 -std=c++17 -Wall src/member_b_overlap.cpp -o bin/member_b_overlap 2>&1 | tee -a "$LOG"
mpicxx -O3 -std=c++17 -Wall src/overlap_benchmark.cpp -o bin/overlap_benchmark 2>&1 | tee -a "$LOG"
for b in ping_pong member_b_overlap overlap_benchmark; do
  [ -x "bin/$b" ] || { say "BUILD FAILED: $b"; exit 1; }
done

say "== 1. ping-pong (2 ranks, $REPS runs per size) =="
mpirun -np 2 bin/ping_pong --runs "$REPS" 2>&1 | tr -d '\000\r' > "$OUT/pingpong_raw.log"
{ echo "bytes,median_rtt_us,one_way_us,bandwidth_MBps"; grep '^SUMMARY' "$OUT/pingpong_raw.log" | cut -d, -f2-; } \
  > "$OUT/pingpong_summary.csv"
cat "$OUT/pingpong_summary.csv" | tee -a "$LOG"

say "== 2. overlap on the real tree reduction ($DATA, $NP ranks, $REPS reps) =="
mpirun $extra -np "$NP" bin/member_b_overlap "$DATA" --reps "$REPS" --inner 50 --comp-iters 0,1,2,4,8,16,32 \
  2>&1 | tr -d '\000\r' > "$OUT/overlap_app_raw.log"
grep -E '^(SANITY|CHECKSUM_PARTIAL|CONFIG)' "$OUT/overlap_app_raw.log" | tee -a "$LOG"
case "$(basename "$DATA")" in
  clean_full.csv)   REF="trips=23592248,total_fare=460207047.62,total_revenue=674674397.89,hard_anomalies=51792,max_fpm=257989.08" ;;
  sample_500mb.csv) REF="trips=14570340,total_fare=284372916.06,total_revenue=416811784.84,hard_anomalies=31816,max_fpm=257989.08" ;;
  sample_100mb.csv) REF="trips=2914997,total_fare=56780400.80,total_revenue=83268458.17,hard_anomalies=6439,max_fpm=35000.00" ;;
  *) REF="" ;;
esac
got=$(grep '^CHECKSUM_PARTIAL' "$OUT/overlap_app_raw.log" | cut -d, -f2-)
if [ -n "$REF" ] && [ "$got" = "$REF" ]; then say "CHECK,phase1_reference,PASS"; else say "CHECK,phase1_reference,FAIL (got: $got | ref: $REF)"; fi
{ echo "procs,comp_iters,comm_only_us,comp_only_us,blocking_us,nonblocking_us,saved_us,saved_pct,hidden_pct_of_possible"
  grep '^RESULT' "$OUT/overlap_app_raw.log" | cut -d, -f2- | sed 's/[a-z_]*=//g'; } > "$OUT/overlap_app_summary.csv"
cat "$OUT/overlap_app_summary.csv" | tee -a "$LOG"

say "== 3. overlap micro-benchmark (10 MB, 2 ranks, 10 reps each) =="
: > "$OUT/overlap_bench_raw.log"
echo "comp_iters,blocking_s,nonblocking_s,saved_s,saved_pct" > "$OUT/overlap_bench_summary.csv"
for ci in 0 5 20 50 100 200; do
  res=$(mpirun -np 2 bin/overlap_benchmark "$ci" 2>&1 | tr -d '\000\r')
  { echo "# comp_iters=$ci"; echo "$res"; } >> "$OUT/overlap_bench_raw.log"
  v() { echo "$res" | grep "^$1," | head -1 | cut -d, -f2; }
  echo "$ci,$(v BLOCKING_MEDIAN_SEC),$(v NONBLOCKING_MEDIAN_SEC),$(v TIME_SAVED_SEC),$(v TIME_SAVED_PERCENT)" \
    >> "$OUT/overlap_bench_summary.csv"
done
cat "$OUT/overlap_bench_summary.csv" | tee -a "$LOG"

say "== done: results in $OUT (pingpong_*, overlap_app_*, overlap_bench_*) =="
