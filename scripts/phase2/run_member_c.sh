#!/usr/bin/env bash
# Phase 2 (Member C) - strong and weak scaling of the MPI program (src/mpi_analytics.cpp) on the real data.
#
# Usage (repo root, Linux + Open MPI):
#   bash scripts/phase2/run_member_c.sh
#   DATA=data/sample_500mb.csv ROWS_PER_RANK=1800000 bash scripts/phase2/run_member_c.sh
#
# Every timed run: 1 warm-up + REPS repetitions inside the program, time = slowest rank, MEDIAN reported,
# and --verify (result must equal the Phase 1 sequential kernel bin by bin: mismatched_bins=0).
#   1. baselines on the same machine: Phase 1 sequential (T_S) and Phase 1 OpenMP 1/2/4/8 threads
#   2. strong scaling: whole file, P = 1 2 4 8                  (P > cores is marked oversubscribed)
#   3. weak scaling:   ROWS_PER_RANK rows per rank, P = 1 2 4 8 (total rows = P x ROWS_PER_RANK)
# Raw output: results/phase2/scaling_raw.log
# Summaries:  results/phase2/strong_scaling.csv, weak_scaling.csv, omp_baseline.csv
# Plots:      python3 scripts/phase2/plot_member_c.py
set -u
cd "$(dirname "$0")/../.."
DATA="${DATA:-data/clean_full.csv}"
REPS="${REPS:-5}"
ROWS_PER_RANK="${ROWS_PER_RANK:-2900000}"   # 8 x 2.9M = 23.2M <= 23,592,248 rows in clean_full.csv
OUT=results/phase2
mkdir -p bin "$OUT"
RAW="$OUT/scaling_raw.log"
: > "$RAW"
CORES=$(nproc)
log() { echo "$@" | tee -a "$RAW"; }

log "== build =="
mpicxx -O3 -std=c++17 -Wall src/mpi_analytics.cpp -o bin/mpi_analytics 2>&1 | tee -a "$RAW"
g++ -O3 -fopenmp -std=c++17 src/sequential.cpp -o bin/sequential 2>&1 | tee -a "$RAW"
g++ -O3 -fopenmp -std=c++17 src/parallel_omp.cpp -o bin/parallel_omp 2>&1 | tee -a "$RAW"
for b in mpi_analytics sequential parallel_omp; do [ -x "bin/$b" ] || { log "BUILD FAILED: $b"; exit 1; }; done
log "ENV,$(uname -r),cores=$CORES,$(mpirun --version | head -1)"
log "DATA,$DATA,reps=$REPS,rows_per_rank=$ROWS_PER_RANK"

log "== 1. baselines (Phase 1 code, same machine) =="
./bin/sequential "$DATA" "$REPS" 2>&1 | tr -d '\000\r' | tee -a "$RAW" | grep -E "SEQ_MEDIAN|CHECKSUM"
./bin/parallel_omp "$DATA" scaling "$REPS" 2>&1 | tr -d '\000\r' | tee -a "$RAW" | grep -E "^VERIFY"

run_mpi() {   # $1 = tag, $2 = P, rest = extra args
  local tag=$1 p=$2; shift 2
  local extra=""; [ "$p" -gt "$CORES" ] && extra="--oversubscribe"
  log "RUN,$tag,procs=$p,oversubscribed=$([ -n "$extra" ] && echo yes || echo no)"
  mpirun $extra -np "$p" bin/mpi_analytics "$DATA" --reps "$REPS" --verify "$@" 2>&1 | tr -d '\000\r' \
    | tee -a "$RAW" | grep -E "^(CONFIG|MPI_MEDIAN|CHECKSUM|VERIFY)"
}

log "== 2. strong scaling (whole file) =="
for P in 1 2 4 8; do run_mpi strong "$P"; done

log "== 3. weak scaling ($ROWS_PER_RANK rows per rank) =="
for P in 1 2 4 8; do run_mpi weak "$P" --rows-per-rank "$ROWS_PER_RANK"; done

python3 - "$RAW" "$OUT" "$CORES" <<'PY'
import sys, re
raw, out, cores = sys.argv[1], sys.argv[2], int(sys.argv[3])
lines = open(raw, errors="replace").read().splitlines()
ts = None
omp = []
runs, cur = [], None
for ln in lines:
    if ln.startswith("SEQ_MEDIAN"):
        ts = float(ln.split(",")[1])
    if ln.startswith("SCALE,"):
        f = ln.split(",")
        omp.append((int(f[1]), float(f[3])))
    m = re.match(r"RUN,(\w+),procs=(\d+),oversubscribed=(\w+)", ln)
    if m:
        cur = {"tag": m[1], "p": int(m[2]), "over": m[3], "rows": "", "t": None, "comp": None, "comm": None, "verify": "MISSING"}
        runs.append(cur); continue
    if cur is None: continue
    if ln.startswith("CONFIG,"):
        cur["rows"] = re.search(r"rows=(\d+)", ln)[1]
    elif ln.startswith("MPI_MEDIAN,"):
        f = ln.split(",")
        cur["t"] = float(f[2]); cur["comp"] = float(f[3].split("=")[1]); cur["comm"] = float(f[4].split("=")[1])
    elif ln.startswith("VERIFY,"):
        cur["verify"] = "PASS" if "PASS" in ln and "mismatched_bins=0" in ln else "FAIL"

def write(tag, name):
    rs = [r for r in runs if r["tag"] == tag and r["t"]]
    if not rs: return
    t1 = rs[0]["t"]
    with open(f"{out}/{name}", "w") as f:
        f.write("procs,rows,T_median_s,compute_s,comm_s,speedup_vs_p1,efficiency,speedup_vs_seq,verify,oversubscribed\n")
        for r in rs:
            if tag == "strong":
                s = t1 / r["t"]; e = s / r["p"]
            else:                      # weak: efficiency = T1 / Tp, "speedup" = scaled speedup p*T1/Tp
                e = t1 / r["t"]; s = r["p"] * e
            sseq = f"{ts / r['t']:.4f}" if (ts and tag == "strong") else ""
            f.write(f"{r['p']},{r['rows']},{r['t']:.6f},{r['comp']:.6f},{r['comm']:.6f},{s:.4f},{e:.4f},{sseq},{r['verify']},{r['over']}\n")
    print(open(f"{out}/{name}").read())

print(f"T_S (Phase 1 sequential, median) = {ts}")
if omp:
    with open(f"{out}/omp_baseline.csv", "w") as f:
        f.write("threads,T_median_s,speedup_vs_seq\n")
        for t in sorted({t for t, _ in omp}):
            v = sorted(x for tt, x in omp if tt == t); n = len(v)
            med = v[n // 2] if n % 2 else 0.5 * (v[n // 2 - 1] + v[n // 2])
            f.write(f"{t},{med:.6f},{(ts / med) if ts else 0:.4f}\n")
    print(open(f"{out}/omp_baseline.csv").read())
write("strong", "strong_scaling.csv")
write("weak", "weak_scaling.csv")
PY
log "== done: $OUT/strong_scaling.csv, $OUT/weak_scaling.csv, raw log $RAW =="
