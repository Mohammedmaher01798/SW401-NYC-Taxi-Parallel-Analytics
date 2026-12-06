#!/usr/bin/env bash
# Phase 2 bonus - hybrid MPI + OpenMP vs. pure MPI vs. pure OpenMP, all measured on the same machine.
#
# Usage (repo root, Linux + OpenMPI):
#   bash scripts/phase2/run_hybrid.sh                       # data/clean_full.csv, 5 reps
#   DATA=data/sample_500mb.csv REPS=5 bash scripts/phase2/run_hybrid.sh
#
# Runs, with 1 warm-up + REPS timed repetitions each (median reported):
#   * sequential baseline T_S                 (bin/sequential, Phase 1 code)
#   * pure OpenMP, 1/2/4/8 threads            (bin/parallel_omp scaling, Phase 1 code)
#   * MPI ranks x OpenMP threads, every P x T with P*T = number of cores (and P*T = 8 if cores < 8)
# Every MPI configuration also runs --verify (must print mismatched_bins=0).
# Raw output: results/phase2/hybrid_raw.log   Summary: results/phase2/hybrid_summary.csv
set -u
cd "$(dirname "$0")/../.."
DATA="${DATA:-data/clean_full.csv}"
REPS="${REPS:-5}"
OUT=results/phase2
mkdir -p bin "$OUT"
RAW="$OUT/hybrid_raw.log"
: > "$RAW"
CORES=$(nproc)

echo "== build ==" | tee -a "$RAW"
mpicxx -O3 -fopenmp -std=c++17 -Wall src/mpi_analytics.cpp -o bin/mpi_analytics 2>&1 | tee -a "$RAW"
g++ -O3 -fopenmp -std=c++17 src/sequential.cpp -o bin/sequential 2>&1 | tee -a "$RAW"
g++ -O3 -fopenmp -std=c++17 src/parallel_omp.cpp -o bin/parallel_omp 2>&1 | tee -a "$RAW"
{ echo "ENV,$(uname -r),cores=$CORES,$(mpirun --version | head -1)"; echo "DATA,$DATA,reps=$REPS"; } | tee -a "$RAW"

echo "== sequential baseline ==" | tee -a "$RAW"
./bin/sequential "$DATA" "$REPS" | tee -a "$RAW" | grep -E "SEQ_MEDIAN|CHECKSUM"

echo "== pure OpenMP (Phase 1 code) ==" | tee -a "$RAW"
./bin/parallel_omp "$DATA" scaling "$REPS" | tee -a "$RAW" | grep -E "VERIFY"

echo "== hybrid MPI x OpenMP ==" | tee -a "$RAW"
TOTALS="$CORES"; [ "$CORES" -lt 8 ] && TOTALS="$CORES 8"
for TOT in $TOTALS; do
  for P in 1 2 4 8; do
    [ "$P" -gt "$TOT" ] && continue
    T=$((TOT / P)); [ $((P * T)) -ne "$TOT" ] && continue
    extra="--bind-to none"; [ "$P" -gt "$CORES" ] && extra="$extra --oversubscribe"
    echo "RUN,ranks=$P,threads=$T" | tee -a "$RAW"
    OMP_NUM_THREADS=$T mpirun $extra -np "$P" bin/mpi_analytics "$DATA" --threads "$T" --reps "$REPS" --verify \
      2>&1 | tee -a "$RAW" | grep -E "MPI_MEDIAN|VERIFY"
  done
done

python3 - "$RAW" "$OUT/hybrid_summary.csv" <<'PY'
import sys, re, statistics
raw, out = sys.argv[1], sys.argv[2]
lines = open(raw).read().splitlines()
ts = None; omp = {}; rows = []; cur = None; ok = {}
for l in lines:
    if l.startswith("SEQ_MEDIAN,"): ts = float(l.split(",")[1])
    m = re.match(r"SCALE,(\d+),\d+,([\d.]+)", l)
    if m: omp.setdefault(int(m.group(1)), []).append(float(m.group(2)))
    m = re.match(r"RUN,ranks=(\d+),threads=(\d+)", l)
    if m: cur = (int(m.group(1)), int(m.group(2)))
    m = re.match(r"MPI_MEDIAN,\d+,([\d.]+),compute=([\d.]+),comm=([\d.]+)", l)
    if m and cur: rows.append([cur[0], cur[1], *map(float, m.groups())])
    if l.startswith("VERIFY,mpi_vs_serial") and cur: ok[cur] = "PASS" if ",PASS," in l else "FAIL"
with open(out, "w") as f:
    f.write("model,ranks,threads,cores_used,T_median_s,compute_s,comm_s,speedup_vs_seq,verify\n")
    for t in sorted(omp):
        med = statistics.median(omp[t])
        f.write(f"openmp,1,{t},{t},{med:.6f},,,{ts/med:.4f},phase1\n")
    for p, t, tot, comp, comm in rows:
        model = "mpi" if t == 1 else ("openmp_in_1_rank" if p == 1 else "hybrid")
        f.write(f"{model},{p},{t},{p*t},{tot:.6f},{comp:.6f},{comm:.6f},{ts/tot:.4f},{ok.get((p,t),'?')}\n")
print(f"T_S (sequential median) = {ts:.6f} s")
print(open(out).read())
PY
echo "summary written to $OUT/hybrid_summary.csv"
