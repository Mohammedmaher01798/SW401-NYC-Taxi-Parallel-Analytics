# Phase 2 – Member A: MPI Implementation

Code: [`src/mpi_analytics.cpp`](../src/mpi_analytics.cpp), [`src/mpi_common.h`](../src/mpi_common.h).
The Phase 1 files (`common.h`, `sequential.cpp`, `parallel_omp.cpp`) are reused unchanged.

## 1. What is computed

The same computation as Phase 1, over 6384 bins (266 pickup zones × 24 hours):

* **Pass 1:** per bin, compute trips, Σdistance, Σfare, Σrevenue, Σtip%, Σfpm and Σfpm². Globally, compute the hard-anomaly count (fare/mile > $100) and the max fare/mile.
* **Pass 2:** z-score anomalies, meaning trips whose fare/mile is above mean + 3·sd of their bin (only for bins with ≥ 30 trips).

## 2. Data decomposition (and why)

**1-D block decomposition of the rows.** Each rank owns one contiguous block of rows and keeps a private copy of all 6384 bins.

* Pass 1 has no dependency between trips, so every rank works on its own rows without communicating.
* Pass 2 needs only the 6384 per-bin thresholds, which are small (6384 doubles = 51 KB), not other ranks' rows.
* So **only bins travel over the network, never rows**. Per rank that is 6384 × 6 doubles + 6384 counts ≈ 357 KB, no matter how big the dataset is. The rows (about 18 bytes each in memory, about 34 bytes each in the CSV) stay where they are.
* Blocks are contiguous, so each rank streams its columns sequentially, keeping the Phase 1 SoA cache locality.

A decomposition by bin (zone) was rejected for three reasons:
* rows would have to be shuffled to their owner rank (all-to-all on the full dataset);
* zones are very unbalanced (a few Manhattan zones hold most trips);
* the file is not sorted by zone.

## 3. Data flow

```
                 CSV file (shared disk)
   ┌──────────┬──────────┬──────────┬──────────┐
   │ bytes    │ bytes    │ bytes    │ bytes    │   --dist read: each rank reads its own byte range
   │ [0,S/4)  │ [S/4,S/2)│ ...      │ ...      │   (file size S via MPI_Bcast)
   └────┬─────┴────┬─────┴────┬─────┴────┬─────┘
     rank 0     rank 1     rank 2     rank 3       pass 1: local bins (no communication)
        │◄─────────┴──────────┴──────────┘         MPI_Reduce (or Send/Recv tree) of bins → rank 0
        │                                          MPI_Allreduce: hard-anomaly count (SUM), max fare/mile (MAX)
     rank 0: thresholds = mean + 3·sd per bin
        ├─────────►─────────►──────────►           MPI_Bcast (or Send/Recv tree) of 6384 thresholds
     rank 0     rank 1     rank 2     rank 3       pass 2: local anomaly counts
        │◄─────────┴──────────┴──────────┘         MPI_Reduce (or tree) of anomaly counts → rank 0
     rank 0: final result + checksum               MPI_Gather: per-rank row counts and timings
```

**Row ownership in `--dist read`:** a line belongs to the rank whose byte range contains its first byte. Rank r reads `[S·r/p, S·(r+1)/p)` and does two things:
* it skips a partial first line, because that line belongs to rank r−1;
* it finishes its last line even if the line crosses the boundary.

Every row is therefore read exactly once, with no communication.

## 4. MPI operations used

| Operation | Where | Why |
|---|---|---|
| `MPI_Bcast` | file size; thresholds (`--reduce coll`) | one value or array from rank 0 to all |
| `MPI_Scatter` | `--dist scatter`: each rank's row count | one int per rank |
| `MPI_Scatterv` | `--dist scatter`: the 5 SoA columns | uneven block sizes (n not divisible by p) |
| `MPI_Reduce` (SUM) | pass-1 bins, pass-2 anomaly counts → rank 0 | only rank 0 needs the final table |
| `MPI_Allreduce` (SUM / MAX) | hard-anomaly count, max fare/mile | global scalars |
| `MPI_Gather` | per-rank row counts and per-rank timings | load-balance report |
| `MPI_Send` / `MPI_Recv` | `--reduce p2p`: binomial-tree reduction and broadcast | hand-written point-to-point alternative to `MPI_Reduce`/`MPI_Bcast`, ⌈log₂ p⌉ rounds |
| `MPI_Barrier`, `MPI_Wtime` | timing | all ranks start each repetition together |

## 5. Correctness

`--verify` makes rank 0 do three things:
* load the whole file;
* run the Phase 1 `aggregate_serial()`;
* compare it with the MPI result using the Phase 1 `compare_results()`, which needs exact counts and relative error ≤ 1e-9 on every sum, giving `mismatched_bins=0`.

[`scripts/phase2/verify_mpi.sh`](../scripts/phase2/verify_mpi.sh) runs this for p = 1, 2, 4, 8, for three modes (read+coll, read+p2p, scatter+coll), and for each dataset. It also checks the printed `CHECKSUM` line against the Phase 1 reference checksums.

**Result (`results/phase2/verify_mpi.log`): 36 / 36 PASS.** Every combination of the following matched:
* datasets: `sample_100mb.csv`, `sample_500mb.csv`, `clean_full.csv`;
* p = 1, 2, 4, 8;
* modes: read+coll, read+p2p, scatter+coll.

Each run printed `VERIFY,mpi_vs_serial,PASS,mismatched_bins=0`, and its `CHECKSUM` line was identical to the Phase 1 reference.

The runs used a Kali Linux VM (kernel 7.2.15) with 4 vCPUs, g++ 16.2.0 and Open MPI 6.0.0rc2. p = 8 ran with 2 ranks per vCPU. These verification runs use `--reps 1`, so their timings are not benchmark results.

Floating-point sums are added in a different order than in the serial code, exactly as with OpenMP in Phase 1. That is why sums are compared with a relative tolerance.

## 6. How to build and run

```bash
sudo apt install -y build-essential openmpi-bin libopenmpi-dev
mpicxx -O3 -std=c++17 src/mpi_analytics.cpp -o bin/mpi_analytics
bash scripts/phase2/verify_mpi.sh                      # correctness, all modes
mpirun -np 4 bin/mpi_analytics data/clean_full.csv     # timing run (1 warm-up + 5 reps)
```

Options:
* `--dist read|scatter`
* `--reduce coll|p2p`
* `--reps N`
* `--rows-per-rank N`
* `--verify`
* `--out results.csv`

Machine-readable output lines:
* `CONFIG`
* `DISTRIBUTE_SECONDS`
* `RANK_ROWS`
* `MPI_TIME,p,rep,total,compute=,comm=` (slowest rank)
* `RANK_TIME`
* `MPI_MEDIAN`
* `CHECKSUM`
* `VERIFY`

Timing follows the Phase 1 protocol:
* data loading is excluded, and reported separately as `DISTRIBUTE_SECONDS`;
* 1 warm-up run and then `--reps` timed runs;
* each repetition's time is the slowest rank's time, and the median is reported.

## 7. Hooks for Members B and C

* **Member B (overlap):** the communication steps are the bin reduction after pass 1 and the anomaly reduction after pass 2, both inside `mpi_kernel()`. A natural non-blocking version splits pass 2 into chunks. It starts `MPI_Isend`/`MPI_Irecv` for the anomaly counts of the bins already finished while computing the rest, then calls `MPI_Waitall`. `compute=` and `comm=` in the output give the blocking baseline.
* **Member C (scaling):**
  * Strong scaling: run with a fixed file and `-np 1 2 4 8`.
  * Weak scaling: use `--rows-per-rank N`, which processes the first N·p rows of the file. For example, `N = 2900000` stays within `clean_full.csv` (23.59 M rows) up to p = 8.
  * Use the `MPI_MEDIAN` lines, and `scripts/phase2/hostfile` for `mpirun --hostfile`.

## 8. Bonus: hybrid MPI + OpenMP

Build with `-fopenmp` and add `--threads T`. Each of the P ranks then splits its own block of rows over T OpenMP threads, using the same strategy that won in Phase 1:
* every thread keeps its own private copy of the bins, so there is no sharing and no locks;
* `reduction(+:hard) reduction(max:maxf)` for the global scalars;
* the private copies are merged in a `parallel for` over the bins.

MPI is initialised with `MPI_Init_thread(..., MPI_THREAD_FUNNELED, ...)`. Only the master thread calls MPI, and only outside the parallel regions. Without `--threads` (T = 1) the kernel is exactly the pure-MPI code above.

```bash
mpicxx -O3 -fopenmp -std=c++17 src/mpi_analytics.cpp -o bin/mpi_analytics
OMP_NUM_THREADS=2 mpirun --bind-to none -np 2 bin/mpi_analytics data/clean_full.csv --threads 2 --verify
bash scripts/phase2/run_hybrid.sh        # all P x T splits + pure OpenMP + T_S, 5 reps, median
```

[`scripts/phase2/run_hybrid.sh`](../scripts/phase2/run_hybrid.sh) measures everything on the same machine:
* the sequential T_S;
* pure OpenMP (Phase 1 code, 1/2/4/8 threads);
* every split of the cores into P ranks × T threads.

Every hybrid configuration is also checked with `--verify`. The script writes `results/phase2/hybrid_summary.csv`.

Why hybrid can help:
* fewer ranks means fewer copies of the bins to reduce, so the reduction tree is shallower and moves less data;
* threads share one copy of the data inside a node, while MPI still lets the work span several nodes.

Why it can hurt:
* each OpenMP region adds fork/join and merge costs;
* on a single node, pure MPI already has no network cost.

### Results (Kali VM, 4 vCPUs, Open MPI 6.0.0rc2, `clean_full.csv`, median of 5 runs after warm-up)

Source: [`results/phase2/hybrid_summary.csv`](../results/phase2/hybrid_summary.csv) and the raw log `results/phase2/hybrid_raw.log`.
* T_S (sequential, same VM) = **0.194785 s**.
* MPI reports `thread_level=1` (`MPI_THREAD_FUNNELED`).
* Every MPI/hybrid row printed `VERIFY,mpi_vs_serial,PASS,mismatched_bins=0`.

| Configuration (ranks × threads) | Cores used | Median T (s) | Compute (s) | Comm (s) | Speedup vs T_S |
|---|:---:|:---:|:---:|:---:|:---:|
| Phase 1 OpenMP code, 4 threads | 4 | 0.084857 | – | – | 2.2954 |
| 1 × 4 (OpenMP inside one rank) | 4 | 0.068974 | 0.068352 | 0.000589 | 2.8240 |
| **2 × 2 (hybrid)** | 4 | **0.063152** | 0.062162 | 0.003461 | **3.0844** |
| 4 × 1 (pure MPI) | 4 | 0.069481 | 0.065368 | 0.011502 | 2.8034 |
| 1 × 8 | 8 (oversubscribed) | 0.060690 | 0.059736 | 0.000612 | 3.2095 |
| 2 × 4 | 8 (oversubscribed) | 0.084430 | 0.079999 | 0.007340 | 2.3071 |
| 4 × 2 | 8 (oversubscribed) | 0.076851 | 0.071711 | 0.015779 | 2.5346 |
| 8 × 1 (pure MPI) | 8 (oversubscribed) | 0.093936 | 0.085533 | 0.023447 | 2.0736 |

Observations, using the 4-core rows, which are the ones that fit the machine:
* The **2 × 2 hybrid is the fastest** (3.08×), ahead of pure MPI (4 × 1, 2.80×) and of OpenMP inside one rank (1 × 4, 2.82×).
* Communication time grows with the number of ranks: 0.000589 s (1 rank), 0.003461 s (2 ranks), 0.011502 s (4 ranks). With 2 ranks instead of 4 there are half as many copies of the bins to reduce, so communication is **3.3× lower** than in pure MPI.
* Compute time is also slightly lower than in pure MPI (0.062162 s vs 0.065368 s).
* The 8-core rows run 2 processes or threads per vCPU, so they mostly measure time-slicing of the VM, not scaling. The more MPI ranks they use, the slower they get, because communication rises to 0.023447 s at 8 ranks.
* These numbers come from a 4-vCPU VM. They should not be mixed with the Phase 1 table (native Windows, i7-6700HQ), which is why the script re-measures T_S and pure OpenMP on the same VM.
