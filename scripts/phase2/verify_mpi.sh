#!/usr/bin/env bash
# Phase 2 (Member A) - build the MPI code and check that it reproduces the Phase 1 results exactly.
#
# Usage (from the repo root, on Linux with OpenMPI):
#   bash scripts/phase2/verify_mpi.sh                 # data in ./data
#   DATA_DIR=/mnt/hgfs/data bash scripts/phase2/verify_mpi.sh
#
# For every dataset found and every p in 1 2 4 8, and for every distribution/reduction mode, it checks:
#   * VERIFY,mpi_vs_serial,PASS,mismatched_bins=0   (MPI result == Phase 1 sequential kernel, bin by bin)
#   * the CHECKSUM line equals the Phase 1 reference checksum for that file
# Output is also saved to results/phase2/verify_mpi.log
set -u
cd "$(dirname "$0")/../.."
DATA_DIR="${DATA_DIR:-data}"
OUT=results/phase2
mkdir -p bin "$OUT"
LOG="$OUT/verify_mpi.log"
: > "$LOG"
say() { echo "$@" | tee -a "$LOG"; }

say "== environment =="
{ uname -a; mpicxx --version | head -1; mpirun --version | head -1; echo "cores: $(nproc)"; } 2>&1 | tee -a "$LOG"

say "== build =="
mpicxx -O3 -std=c++17 -Wall src/mpi_analytics.cpp -o bin/mpi_analytics 2>&1 | tee -a "$LOG"
[ -x bin/mpi_analytics ] || { say "BUILD FAILED"; exit 1; }
g++ -O3 -fopenmp -std=c++17 src/sequential.cpp -o bin/sequential 2>&1 | tee -a "$LOG"
./bin/sequential --selftest | tee -a "$LOG"

# Phase 1 reference checksums (project rules)
declare -A REF
REF[clean_full.csv]="CHECKSUM,trips=23592248,total_fare=460207047.62,total_revenue=674674397.89,z_anomalies=26484,hard_anomalies=51792,max_fpm=257989.08"
REF[sample_500mb.csv]="CHECKSUM,trips=14570340,total_fare=284372916.06,total_revenue=416811784.84,z_anomalies=17385,hard_anomalies=31816,max_fpm=257989.08"
REF[sample_100mb.csv]="CHECKSUM,trips=2914997,total_fare=56780400.80,total_revenue=83268458.17,z_anomalies=6618,hard_anomalies=6439,max_fpm=35000.00"

CORES=$(nproc)
pass=0; fail=0
for f in sample_100mb.csv sample_500mb.csv clean_full.csv; do
  path="$DATA_DIR/$f"
  [ -f "$path" ] || { say "SKIP,$f (not found in $DATA_DIR)"; continue; }
  for p in 1 2 4 8; do
    extra=""; [ "$p" -gt "$CORES" ] && extra="--oversubscribe"
    for mode in "--dist read --reduce coll" "--dist read --reduce p2p" "--dist scatter --reduce coll"; do
      res=$(mpirun $extra -np "$p" bin/mpi_analytics "$path" $mode --reps 1 --verify 2>&1)
      echo "$res" >> "$LOG"
      cks=$(echo "$res" | grep '^CHECKSUM' | tr -d '\r')
      ver=$(echo "$res" | grep '^VERIFY' | tr -d '\r')
      if [ "$cks" = "${REF[$f]}" ] && [ "$ver" = "VERIFY,mpi_vs_serial,PASS,mismatched_bins=0" ]; then
        say "PASS,$f,p=$p,$mode"; pass=$((pass+1))
      else
        say "FAIL,$f,p=$p,$mode -> $cks | $ver"; fail=$((fail+1))
      fi
    done
  done
done
say "== summary: $pass passed, $fail failed (log: $LOG) =="
[ "$fail" -eq 0 ]
