#!/usr/bin/env bash
# Phase 2 bonus - TCP query service with client timeout: slow server vs. crashed server.
#
# Usage (repo root, Linux): bash scripts/phase2/run_rpc_demo.sh
#   DATA=data/sample_100mb.csv bash scripts/phase2/run_rpc_demo.sh      (smaller input, faster)
#
# 1. builds the MPI program, the server and the client
# 2. computes the zone/hour table with MPI (--out) -> results/phase2/zone_hour_results.csv
# 3. scenarios, every client call with a 2000 ms timeout unless stated:
#    A normal server            B slow server (--delay-ms 3000)      C frozen server (kill -STOP, then -CONT)
#    D killed server (kill -9)  E server killed while answering (crash mid-request)
# Log: results/phase2/rpc_demo.log
set -u
cd "$(dirname "$0")/../.."
DATA="${DATA:-data/clean_full.csv}"
PORT="${PORT:-5401}"
OUT=results/phase2
mkdir -p bin "$OUT"
LOG="$OUT/rpc_demo.log"
TABLE="$OUT/zone_hour_results.csv"
: > "$LOG"
say() { echo "$@" | tee -a "$LOG"; }
client() { say "\$ query_client $*"; ./bin/query_client 127.0.0.1 "$PORT" "$@" 2>&1 | tee -a "$LOG"; }
SRV=""
start_server() {
  # readiness = the server's own "listening" line (no probe requests: with --delay-ms they would queue up
  # in front of the real request and distort the experiment)
  local before; before=$(grep -c "SERVER,listening" "$OUT/rpc_server.log" 2>/dev/null || true)
  ./bin/query_server "$TABLE" "$PORT" "$@" >> "$OUT/rpc_server.log" 2>&1 &
  SRV=$!
  for _ in $(seq 1 100); do
    [ "$(grep -c "SERVER,listening" "$OUT/rpc_server.log" 2>/dev/null || true)" -gt "$before" ] && break
    sleep 0.05
  done
  say "# server started: pid=$SRV args=[$*]"
}
stop_server() { kill -9 "$SRV" 2>/dev/null; wait "$SRV" 2>/dev/null; SRV=""; sleep 0.3; }
trap '[ -n "$SRV" ] && kill -9 "$SRV" 2>/dev/null' EXIT

say "== build =="
mpicxx -O3 -fopenmp -std=c++17 src/mpi_analytics.cpp -o bin/mpi_analytics 2>&1 | tee -a "$LOG"
g++ -O2 -std=c++17 -Wall src/query_server.cpp -o bin/query_server 2>&1 | tee -a "$LOG"
g++ -O2 -std=c++17 -Wall src/query_client.cpp -o bin/query_client 2>&1 | tee -a "$LOG"
: > "$OUT/rpc_server.log"

say "== compute the table with MPI ($DATA) =="
mpirun -np 2 bin/mpi_analytics "$DATA" --reps 1 --out "$TABLE" 2>&1 | grep -E "CONFIG|CHECKSUM" | tee -a "$LOG"

say ""; say "== A. normal server =="
start_server
client PING
client "GET 132 18"
client "TOP 5"
client STATS
client "GET 999 0"
stop_server

say ""; say "== B. slow server: every reply delayed 3000 ms =="
start_server --delay-ms 3000
client "GET 132 18" --timeout-ms 2000
sleep 1.5                                   # let the server finish the abandoned request
client "GET 132 18" --timeout-ms 5000
stop_server

say ""; say "== C. frozen server: process stopped with SIGSTOP (alive, but never answers) =="
start_server
kill -STOP "$SRV"; say "# kill -STOP $SRV"
client "GET 132 18" --timeout-ms 2000
kill -CONT "$SRV"; say "# kill -CONT $SRV"
client "GET 132 18" --timeout-ms 2000
stop_server

say ""; say "== D. crashed server: process killed with SIGKILL before the request =="
start_server
stop_server; say "# kill -9 (server process gone, operating system still running)"
client "GET 132 18" --timeout-ms 2000

say ""; say "== E. server killed while it is answering (delay 3000 ms, killed after 1 s) =="
start_server --delay-ms 3000
( sleep 1; kill -9 "$SRV" ) &
client "GET 132 18" --timeout-ms 5000
wait; stop_server

say ""; say "== summary =="
tr -d '\000' < "$LOG" | grep -E '^(== [A-E]\.|RESULT)' | cut -c1-110 | tee "$OUT/rpc_summary.txt"
say "log: $LOG"
