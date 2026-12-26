# SW 401 – Parallel & Distributed Systems: NYC Taxi Analytics

One analytics problem solved with a serial program, OpenMP, MPI, C++ threads and Hadoop MapReduce. All versions give the same result.

| Part | Report | Section |
| :--- | :--- | :--- |
| **Whole project** | [`report_final.pdf`](report_final.pdf) | |
| Phase 1: serial + OpenMP | [`report.pdf`](report.pdf) | [below](#phase-1-parallel-foundations) |
| Phase 2: MPI | [`report_phase2.pdf`](report_phase2.pdf) | [below](#phase-2-scaling-across-nodes-mpi) |
| Phase 3: Hadoop | [`report_final.pdf`](report_final.pdf) | [below](#phase-3-resilience-and-big-data-hadoop) |

---

# Phase 1: Parallel Foundations

Spatial and time-series analytics plus fare-per-mile anomaly detection on **23.59 million NYC TLC Yellow Taxi trip records** (Jan–Aug 2023), implemented in C++17 with a verified sequential baseline and OpenMP shared-memory parallelization.

---

## Repository Structure

```text
SW401-Project/
├── preprocessing/
│   ├── preprocess.py               # Automated download, cleaning, CSV export & sampling
│   └── preprocessing_summary.txt   # Exact before/after record counts and file sizes
├── src/
│   ├── common.h                    # SoA data model, 64B-aligned Bin struct, fast CSV loader
│   ├── sequential.cpp              # Verified sequential baseline (T_S) + --selftest
│   ├── parallel_omp.cpp            # OpenMP scaling, scheduling, sync & cache experiments
│   └── verify_baseline.py          # Independent Python/pandas verification against C++
├── data/                           # Generated locally (CSVs/Parquets excluded via .gitignore)
├── plots/
│   ├── run_experiments.ps1         # Windows end-to-end compile, benchmark & plot runner
│   ├── make_plots.py               # Generates PNG figures and CSV summary tables
│   ├── benchmark_summary.csv       # Scaling table (T_S, T_P, Speedup, Efficiency, serial f)
│   ├── schedule_summary.csv        # Static / dynamic / guided chunk-size timings
│   ├── sync_cache_summary.csv      # Sync & memory-hierarchy timings
│   └── *.png                       # Publication plots embedded in report.pdf
├── report_draft.md                 # Complete Phase 1 Markdown report source
└── report.pdf                      # Final 7-page Phase 1 PDF report
```

---

## Dataset & Preprocessing

Raw data comes from the official NYC TLC Yellow Taxi Parquet files (`yellow_tripdata_2023-01.parquet` through `yellow_tripdata_2023-08.parquet`). Because large `.parquet` and `.csv` files are excluded from Git via `.gitignore`, reproduce the dataset locally by running:

```bash
pip install pandas pyarrow numpy matplotlib
python preprocessing/preprocess.py
```

### Before & After Statistics (`preprocessing/preprocessing_summary.txt`)

| Dataset | Records | Size | Notes |
| :--- | :---: | :---: | :--- |
| **Raw Input (8 Parquet files)** | 25,224,937 | 415.9 MB | Compressed Parquet |
| **Cleaned Full (`data/clean_full.csv`)** | **23,592,248** | **809.5 MB (0.810 GB)** | 93.53% retained; 8 numeric cols, `\n` line endings |
| **500 MB Sample (`data/sample_500mb.csv`)** | 14,570,340 | 500.0 MB | Fixed-seed (`401`) Bernoulli subset |
| **100 MB Sample (`data/sample_100mb.csv`)** | 2,914,997 | 100.0 MB | Nested fixed-seed (`401`) Bernoulli subset |

---

## Build, Verification & Execution

### Windows (PowerShell + MinGW-w64 `g++`)
Run the full automated compile, self-test, benchmark, and plotting pipeline:

```powershell
powershell -ExecutionPolicy Bypass -File plots\run_experiments.ps1
```

Or compile and verify manually:

```powershell
mkdir bin, results -Force | Out-Null
g++ -O3 -fopenmp -std=c++17 src/sequential.cpp   -o bin/sequential.exe
g++ -O3 -fopenmp -std=c++17 src/parallel_omp.cpp -o bin/parallel_omp.exe

.\bin\sequential.exe --selftest
.\bin\sequential.exe data/sample_100mb.csv 5 results/seq_results_100mb.csv
python src/verify_baseline.py data/sample_100mb.csv results/seq_results_100mb.csv
```

### Linux (GCC + `perf stat` / `gprof`)

```bash
mkdir -p bin results
g++ -O3 -fopenmp -std=c++17 src/sequential.cpp   -o bin/sequential
g++ -O3 -fopenmp -std=c++17 src/parallel_omp.cpp -o bin/parallel_omp

./bin/sequential --selftest
./bin/sequential data/clean_full.csv 5 results/seq_results_full.csv
./bin/parallel_omp data/clean_full.csv all 5

# Profiling with perf stat & gprof
perf stat ./bin/parallel_omp data/clean_full.csv cache 3
g++ -O2 -fopenmp -pg -std=c++17 src/parallel_omp.cpp -o bin/parallel_omp_pg
./bin/parallel_omp_pg data/sample_100mb.csv all 3 > /dev/null
gprof ./bin/parallel_omp_pg gmon.out | head -n 60
```

---

## Phase 1 Key Results

Evaluated on an **Intel Core i7-6700HQ @ 2.60 GHz** (4 physical cores / 8 logical threads, 256 KB L2/core, 6 MB L3, 16 GB RAM, median of 5 runs after warm-up) and cross-profiled on a **Kali Linux VM** (4 vCPUs):

### 1. OpenMP Scaling (`clean_full.csv`, 23,592,248 records, $T_S = 0.154284\text{ s}$)

| Threads ($p$) | Median $T_P$ (s) | Speedup ($S = T_S/T_P$) | Efficiency ($E = S/p$) | Serial Fraction ($f$) |
| :---: | :---: | :---: | :---: | :---: |
| 1 | 0.174602 | 0.8836 | 0.8836 | — |
| 2 | 0.127677 | 1.2084 | 0.6042 | 0.6551 |
| 4 | 0.074436 | 2.0727 | 0.5182 | 0.3099 |
| **8** | **0.050904** | **3.0309** | **0.3789** | **0.2342** |

### 2. Synchronization, Scheduling & Memory Hierarchy Highlights
- **Synchronization (8 threads, `sample_100mb.csv`):** Thread-local `Bin[6384]` arrays + parallel merge (`0.008185 s`) outperformed `#pragma omp atomic` (`0.048242 s`, $5.89\times$ slower) and `#pragma omp critical` (`0.531056 s`, $64.88\times$ slower).
- **Scheduling (8 threads, `clean_full.csv`):** `guided` with `chunk=4096` achieved the lowest median time (`0.042929 s`), slightly ahead of `static` default (`0.043791 s`), while fine-grained `chunk=64` degraded both `static` (`0.078344 s`) and `dynamic` (`0.068946 s`).
- **Memory Hierarchy (`clean_full.csv`):**
  - *Strided access:* `stride=1024` slowed traversal by $9.30\times$ serially (`0.030459 s` $\to$ `0.283336 s`) and $40.63\times$ on 8 threads (`0.005242 s` $\to$ `0.212971 s`).
  - *Layout (AoS 24 B vs. SoA 6 B):* SoA improved 8-thread performance by $2.76\times$ on Windows (`0.020891 s` $\to$ `0.007563 s`) and $2.42\times$ on Linux (`0.022441 s` $\to$ `0.009281 s`).
  - *False sharing (40M iters, 8 threads):* 64B-padded counters (`0.045520 s`) and `reduction(+:tot)` (`0.043567 s`) avoided the cache-line invalidation penalty of adjacent counters (`0.074967 s`).
- **Linux Profiling (`perf stat` & `gprof`):** `perf stat` recorded `15,228.30 msec` `task-clock`, `50,034` context switches, and `89,559` page faults (`8.8727 s` elapsed); `gprof` confirmed sequential CSV I/O (`load_csv`, `0.27 s`) is $13.5\times$ slower than sequential compute (`aggregate_serial`, `0.02 s`) on `sample_100mb.csv`.

![OpenMP Speedup vs Threads](plots/speedup_vs_threads.png)
![Cache and Memory Hierarchy Experiments](plots/cache_experiments.png)

Full analysis, tables, and plots are available in [`report.pdf`](report.pdf) and [`report_draft.md`](report_draft.md).

---

# Phase 2: Scaling Across Nodes (MPI)

Distributed-memory version of the same computation. It is verified to reproduce the Phase 1 results exactly.

**Report:** [`report_phase2.pdf`](report_phase2.pdf) (source: [`docs/phase2_report.html`](docs/phase2_report.html)).

## New files

```text
src/
├── mpi_common.h        # byte-range CSV loader (each rank reads only its slice) + bin packing for reductions
├── mpi_analytics.cpp   # MPI program: Scatter/Scatterv, Send/Recv tree, Reduce, Allreduce, Bcast, Gather (+ --threads hybrid)
├── net_common.h        # portable TCP helpers (bonus)
├── query_server.cpp    # TCP query service over the MPI results table (bonus)
├── query_client.cpp    # client with a hard timeout (bonus)
├── ping_pong.c         # latency vs. bandwidth (Member B)
├── member_b_overlap.cpp  # blocking vs. non-blocking tree reduction on the real data (Member B)
└── overlap_benchmark.cpp # 10 MB blocking vs. non-blocking benchmark (Member B)
scripts/phase2/
├── verify_mpi.sh       # build + correctness check vs Phase 1 checksums (p = 1, 2, 4, 8)
├── run_hybrid.sh       # hybrid MPI x OpenMP benchmark (5 reps, median) + summary CSV
├── run_rpc_demo.sh     # query-service demo: normal / slow / frozen / killed server
├── run_member_b.sh     # ping-pong + overlap experiments -> results/phase2/pingpong_*, overlap_*
├── run_member_c.sh     # strong + weak scaling on clean_full.csv (5 reps, --verify) -> results/phase2/*_scaling.csv
├── plot_member_b.py    # plots: ping_pong_graph, overlap_app_graph, overlap_benchmark_graph
├── plot_member_c.py    # plots: strong_scaling_graph, weak_scaling_graph
└── hostfile
docs/
├── phase2_member_A.md  # decomposition, data-flow diagram, MPI calls, verification, hybrid results
├── phase2_member_B.md  # ping-pong and overlap experiments
├── phase2_member_C.md  # strong/weak scaling, MPI vs. OpenMP
├── phase2_rpc_bonus.md # query service, timeout experiment, slow vs. crashed server discussion
└── phase2_report.html  # source of report_phase2.pdf
results/phase2/         # logs and summaries of the runs above
```

## Build & run (Linux + Open MPI)

```bash
sudo apt install -y build-essential openmpi-bin libopenmpi-dev
mpicxx -O3 -fopenmp -std=c++17 src/mpi_analytics.cpp -o bin/mpi_analytics

bash scripts/phase2/verify_mpi.sh                              # correctness, all modes
mpirun -np 4 bin/mpi_analytics data/clean_full.csv             # timing (1 warm-up + 5 reps, median)
mpirun -np 4 bin/mpi_analytics data/clean_full.csv --dist scatter --reduce p2p
mpirun -np 8 bin/mpi_analytics data/clean_full.csv --rows-per-rank 2900000   # weak scaling
mpirun -np 2 bin/mpi_analytics data/clean_full.csv --threads 2               # hybrid MPI + OpenMP

bash scripts/phase2/run_member_c.sh    # strong + weak scaling (all runs verified)
bash scripts/phase2/run_member_b.sh    # ping-pong + overlap
python3 scripts/phase2/plot_member_c.py && python3 scripts/phase2/plot_member_b.py   # plots -> plots/
```

Options:
* `--dist read|scatter`
* `--reduce coll|p2p`
* `--reps N`
* `--rows-per-rank N`
* `--threads T`
* `--verify`
* `--out results.csv`

## Results (Kali Linux VM, 4 vCPUs, Open MPI 6.0.0rc2)

- **Correctness:** `verify_mpi.sh` gave **36 / 36 PASS** (3 datasets × p = 1, 2, 4, 8 × 3 modes). Every checksum was identical to Phase 1, with `mismatched_bins=0`. Log: [`results/phase2/verify_mpi.log`](results/phase2/verify_mpi.log).
- **Bonus: hybrid MPI + OpenMP** (`clean_full.csv`, median of 5): on 4 cores, **2 ranks × 2 threads** was the fastest at 0.063152 s (3.08× vs. sequential on the same VM). Pure MPI (4 × 1) took 0.069481 s, and OpenMP in one rank (1 × 4) took 0.068974 s. Summary: [`results/phase2/hybrid_summary.csv`](results/phase2/hybrid_summary.csv).
- **Bonus: query service:**
  - a slow server and a frozen server both look the same to the client: `TIMEOUT` after about 2000 ms;
  - a killed process gives `REFUSED`, and a process killed mid-reply gives `CLOSED`, but only because the OS is still alive.

  See [`docs/phase2_rpc_bonus.md`](docs/phase2_rpc_bonus.md).

- **Strong scaling** (`clean_full.csv`, median of 5): speedup 1.90× on 2 processes and 2.20× on 4 processes. The kernel is memory-bound, so all processes on one VM share the memory bandwidth. See [`docs/phase2_member_C.md`](docs/phase2_member_C.md) and [`plots/strong_scaling_graph.png`](plots/strong_scaling_graph.png).
- **Weak scaling** (2.9 M rows per process): efficiency 0.63 at 2 and 0.55 at 4 processes. See [`plots/weak_scaling_graph.png`](plots/weak_scaling_graph.png).
- **Ping-pong:** about 0.25 µs one-way latency and a peak of about 7.7 GB/s at 512 KB, with a protocol step at 4 KB. Our 306 KB reduction message is bandwidth-bound. See [`docs/phase2_member_B.md`](docs/phase2_member_B.md).
- **Overlap:** non-blocking `MPI_Isend`/`MPI_Irecv` gave no measurable gain over blocking on a single node; the differences are within the measurement noise.

---

# Phase 3: Resilience and Big Data (Hadoop)

The same computation as two Hadoop Streaming jobs with C++ mappers and reducers, on a Docker cluster with HDFS, YARN and three workers.

**Report:** [`report_final.pdf`](report_final.pdf) (source: [`docs/final_report.html`](docs/final_report.html)).

## New files

```text
src/phase3/
├── aggregate_mapper.cpp / aggregate_combiner.cpp / aggregate_reducer.cpp   # Job 1: per-bin sums + mean + 3 sigma thresholds
├── anomaly_mapper.cpp / count_reducer.cpp                                  # Job 2: statistical anomalies per bin
├── std_thread_analytics.cpp      # the same computation with C++ std::thread
└── hadoop_query_server.cpp / hadoop_query_client.cpp   # TCP query service over the Hadoop result (bonus)
docker/phase3/                    # 1 NameNode, 1 ResourceManager, 3 workers (DataNode + NodeManager)
scripts/phase3/
├── run_all_experiments.sh        # everything below, in order
├── start_cluster.sh / stop_cluster.sh / start_worker.sh / stop_worker.sh
├── run_hadoop.sh                 # one run of the two-job pipeline
├── run_local_tests.sh            # cat | mapper | sort | reducer, without Hadoop
├── run_comparison.sh             # serial / OpenMP / MPI / Hadoop, 3 repetitions, median
├── run_combiner_experiment.sh    # job counters with and without the combiner
├── run_replication_experiment.sh # hdfs setrep 2 -> 3 -> 1 -> 2 with fsck
└── run_failure_experiment.sh     # stops a worker during a job and checks the result
results/phase3/                   # logs, job counters, fsck reports and summaries of the runs in the report
```

## Reproduce

Requirements: Linux, 4 CPUs, 8 GB RAM, Docker with the Compose plugin, `g++`, Open MPI and `python3-matplotlib`. The three CSV files must be real files in `data/` (see [Dataset & Preprocessing](#dataset--preprocessing)); Docker cannot follow symbolic links.

```bash
bash scripts/phase3/run_all_experiments.sh
```

This starts the cluster and runs every Phase 3 experiment. If it is interrupted, run it again: finished steps are skipped. To repeat a finished step, delete its file in `results/phase3/.done/`. For the comparison, also delete `results/phase3/comparison_logs/`.

Single steps:

```bash
bash scripts/phase3/start_cluster.sh                                          # NameNode UI :9870, YARN UI :8088
bash scripts/phase3/run_hadoop.sh data/sample_100mb.csv demo yes clean        # dataset, label, combiner yes/no, keep/clean HDFS files
bash scripts/phase3/run_hadoop_query_service.sh results/phase3/runs/20261226_194650_420721625_full_r1/hadoop_results.csv 5050
bin/phase3/hadoop_query_client 127.0.0.1 5050 GET 161 18                      # in a second terminal
bash scripts/phase3/stop_cluster.sh                                           # --remove also deletes the HDFS data
```

## Results (Kali Linux VM, 4 vCPUs, Hadoop 3.5.0, median of 3)

| Input | Serial (s) | OpenMP, 4 threads (s) | MPI, 4 processes (s) | Hadoop, 2 jobs (s) | HDFS upload (s) |
| :--- | :---: | :---: | :---: | :---: | :---: |
| 100 MB | 0.239 | 0.228 | **0.142** | 77.8 | 8.8 |
| 500 MB | 1.070 | 1.016 | **0.438** | 157.6 | 12.7 |
| Full (810 MB) | 2.036 | 1.933 | **0.801** | 232.3 | 45.5 |

Times cover the whole program (load + compute), so they differ from the kernel-only times of Phases 1 and 2.

![Runtime of the four models](plots/phase3_comparison.png)

- **Correctness:** all 9 timed Hadoop runs match the serial and MPI results in every bin and the Phase 1 checksums ([`verification.txt`](results/phase3/verification.txt)).
- **Combiner (100 MB):** shuffle traffic fell from 99,261,761 to 517,449 bytes (192× less), with identical results.
- **HDFS:** the full file has 7 blocks and uses 1.62 GB with replication 2, 2.43 GB with 3 and 0.81 GB with 1.
- **Worker failure:** we stopped one worker during a job on the full file. Its two map tasks were repeated on another worker, HDFS restored all 7 blocks to 2 replicas, and the result was still correct ([`failure_summary.txt`](results/phase3/failure_experiment/failure_summary.txt)).
