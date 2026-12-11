# Phase 2 – Member C: Scaling Study and Analysis

This part measures how well Member A's MPI program (`src/mpi_analytics.cpp`) scales on the **real data**:

1. **Strong scaling.** Same data (the full file), more processes.
2. **Weak scaling.** The same amount of data per process, so the total data grows with the number of processes.
3. **Comparison** with the Phase 1 OpenMP code on the same machine.

## Environment and how to reproduce

- **Machine.** Kali Linux VM (kernel 7.2.15) with **4 vCPUs**, on a laptop with an i7-6700HQ (4 physical cores / 8 hardware threads). Software: GCC 16.2.0, Open MPI 6.0.0rc2.
- **Single node.** All processes run on this one machine, so the hostfile is `scripts/phase2/hostfile` (`localhost slots=8`).
- **Data.** `data/clean_full.csv`, which holds 23,592,248 rows (the full cleaned Jan–Aug 2023 data).
- **Timing protocol.** This is the same as in Phase 1 and Member A's work:
  - loading the CSV is not timed;
  - each run does 1 warm-up, then 5 timed repetitions;
  - each repetition's time is the slowest process's time;
  - the reported value is the **median**.
- **Correctness.** Every MPI run used `--verify`, which compares the result with the Phase 1 sequential code bin by bin. **All 8 runs passed with `mismatched_bins=0`.** All four strong-scaling runs also reproduce the Phase 1 reference checksum exactly: trips=23592248, total_fare=460207047.62, total_revenue=674674397.89, z_anomalies=26484, hard_anomalies=51792, max_fpm=257989.08.
- **Oversubscription.** The 8-process runs use more processes than the 4 cores. They are marked "oversubscribed" and are not counted as real scaling points.

```
bash scripts/phase2/run_member_c.sh          # results -> results/phase2/
python3 scripts/phase2/plot_member_c.py       # plots   -> plots/
```

| File | Content |
|---|---|
| `scripts/phase2/run_member_c.sh` | builds and runs every experiment below, then writes the summaries |
| `results/phase2/scaling_raw.log` | full output of every run (per-repetition and per-process times) |
| `results/phase2/strong_scaling.csv`, `weak_scaling.csv`, `omp_baseline.csv` | the tables below |
| `plots/strong_scaling_graph.png`, `plots/weak_scaling_graph.png` | the graphs below |

All numbers in this document are copied from these files. The kernel time is split into **compute** (the two local passes over the rows) and **comm** (the time spent in MPI calls, which includes waiting for slower processes). Both are maxima over the processes, so compute + comm can be larger than the total.

---

## Part 1: Strong scaling (full file, 23,592,248 rows)

Baseline on the same machine in the same session: Phase 1 sequential code **T_S = 0.165113 s**.

| Processes P | Time (s) | Compute (s) | Comm (s) | Speedup T1/TP | Efficiency S/P | Speedup vs. T_S | Note |
|---:|---:|---:|---:|---:|---:|---:|---|
| 1 | 0.177042 | 0.175999 | 0.000538 | 1.00 | 1.00 | 0.93 | |
| 2 | 0.092974 | 0.092559 | 0.000984 | 1.90 | 0.95 | 1.78 | |
| 4 | 0.080500 | 0.079582 | 0.010257 | 2.20 | 0.55 | 2.05 | |
| 8 | 0.090981 | 0.084216 | 0.026957 | 1.95 | 0.24 | 1.81 | oversubscribed |

![Strong scaling](../plots/strong_scaling_graph.png)

### Analysis
- **1 → 2 processes: almost ideal.** The speedup is 1.90 (efficiency 0.95), and communication is under 1 ms.
- **2 → 4 processes: the gain flattens.** The speedup is only 2.20 (efficiency 0.55). The main cause is **not communication**. With 4 processes, the compute part alone takes 0.0796 s, while a perfect split of the 1-process compute time would take 0.176 / 4 = 0.044 s. Each process does a quarter of the rows (5.89–5.90 M each, balanced to within 0.2%), but it runs about 1.8× slower than it would alone.
- **Why compute slows down.** The kernel does very little arithmetic per byte it reads, so it is limited by **memory bandwidth**, which all processes on one machine share. The VM's 4 vCPUs may also not map to 4 separate physical cores. The Phase 1 OpenMP code hits the same limit (speedup 2.52 at 4 threads, below), so this comes from the hardware, not from MPI.
- **Communication.** The comm time at P = 4 (~10 ms, about 13% of the run) is mostly processes **waiting** in the reduction for the slowest process. In the last repetition, process 2 finished its compute in 0.066 s while the others took 0.073–0.076 s, and it then waited 0.010 s. The data actually sent is small: 6384 bins × 6 doubles ≈ 306 KB per message. Member B's ping-pong measured about 37 µs for a message of 256 KB and 68 µs for 512 KB on this machine.
- **8 processes (oversubscribed).** The time gets *worse* (0.091 s): 8 processes share 4 vCPUs, so they take turns, and the waiting time grows to 27 ms.
- **Karp–Flatt serial fraction.** e = (1/S − 1/p) / (1 − 1/p) is 0.050 at p = 2 and 0.273 at p = 4. A truly serial part of the code would give the same e at every p. Here e grows quickly, which points to a growing overhead (shared memory bandwidth and waiting) rather than a fixed serial part. Amdahl's law with a fixed serial fraction therefore does not explain this curve well.

---

## Part 2: Weak scaling (2,900,000 rows per process)

Each process gets the same number of rows. The total is P × 2.9 M rows, taken from the start of the file: 8 × 2.9 M = 23.2 M fits inside the 23.59 M rows of `clean_full.csv`. Ideally the time stays constant. Weak-scaling efficiency is E = T1 / TP, and scaled speedup is P × E.

| Processes P | Total rows | Time (s) | Compute (s) | Comm (s) | Efficiency T1/TP | Scaled speedup | Note |
|---:|---:|---:|---:|---:|---:|---:|---|
| 1 | 2,900,000 | 0.020131 | 0.019857 | 0.000196 | 1.00 | 1.00 | |
| 2 | 5,800,000 | 0.031820 | 0.031362 | 0.001026 | 0.63 | 1.27 | |
| 4 | 11,600,000 | 0.036926 | 0.036295 | 0.016193 | 0.55 | 2.18 | |
| 8 | 23,200,000 | 0.076647 | 0.071810 | 0.032794 | 0.26 | 2.10 | oversubscribed |

![Weak scaling](../plots/weak_scaling_graph.png)

### Analysis
- **The time does not stay constant.** It grows from 20 ms to 37 ms between 1 and 4 processes (efficiency 0.55), although each process always has about 2.9 M rows (balanced to within 0.15%).
- **The same per-row work takes longer when more processes run.** With P = 2 both processes need about 0.031 s instead of 0.020 s.
- **With P = 4 the slowdown is uneven.** In the last repetition, processes 2 and 3 finished their compute in 0.021 s, as fast as a process alone. Processes 0 and 1 needed 0.037 s. Processes 2 and 3 then waited about 0.017 s in the reduction for them, and that wait is almost all of the "comm" time at P = 4.
  - The rows are balanced, so the difference comes from the machine. The most likely reason is that the VM's virtual CPUs share physical cores and the memory bus of the 4-core / 8-thread host. This also explains the general slowdown.
- **The fixed parts are small.** In the hybrid MPI+OpenMP results, with everything inside one process (1 process × 4 threads), the time spent in MPI calls was 0.6 ms. The cost here comes from processes competing for the same hardware and waiting for each other, which grows with P.
- **8 processes (oversubscribed).** The efficiency drops to 0.26, as expected when 8 processes share 4 vCPUs.

---

## Part 3: Comparison with Phase 1 OpenMP (same machine, same session)

Phase 1 OpenMP code (`parallel_omp`, "local bins" strategy) on the full file, median of 5. Its results matched the sequential code (`VERIFY,scaling_T*,PASS,mismatched_bins=0`).

| Parallel units | MPI processes (s) | OpenMP threads (s) | MPI speedup vs. T_S | OpenMP speedup vs. T_S |
|---:|---:|---:|---:|---:|
| 1 | 0.177042 | 0.178314 | 0.93 | 0.93 |
| 2 | 0.092974 | 0.112620 | 1.78 | 1.47 |
| 4 | 0.080500 | 0.070758 | 2.05 | 2.33 |
| 8 (oversubscribed) | 0.090981 | 0.066994 | 1.81 | 2.46 |

- **Both models level off at about 2–2.5× on 4 cores.** This confirms the limit is the shared memory bandwidth of the machine, not the programming model.
- **In this session, MPI was faster at 2 units and OpenMP at 4 and 8.** OpenMP keeps 8 threads in one process and was faster than MPI at 8 units: 0.067 s vs. 0.091 s for 8 oversubscribed processes.
- **The ranking at 4 units is not stable between days.** Member A's hybrid run on the same VM on 2026-12-06 (`results/phase2/hybrid_summary.csv`) measured MPI 0.069481 s vs. OpenMP 0.084857 s at 4 units, the opposite order. T_S also differed (0.194785 s then vs. 0.165113 s now). Run-to-run variation on this VM is about 15–20%, so we do not claim either model is faster at 4 units.
- **MPI's real advantage is not visible here.** MPI can use the memory and cores of **several machines**, while OpenMP is limited to one. On one machine both share the same memory bus.

## Topology / data-flow

The program uses a 1-D block decomposition of the rows. Each process reads its own contiguous byte range of the CSV and keeps a private copy of the 6384 (zone, hour) bins. Partial sums are combined at rank 0 with `MPI_Reduce` (or a binomial tree of `MPI_Send`/`MPI_Recv`), `MPI_Allreduce` gives the global hard-anomaly count and maximum, and the per-bin thresholds are sent back with `MPI_Bcast`. The full data-flow diagram and the table of MPI calls are in `docs/phase2_member_A.md`.

---

## Conclusions

1. **Strong scaling.** MPI reaches a speedup of 1.90 on 2 processes and 2.20 on 4 processes (efficiency 0.55) for the full 23.6 M rows. Every run gives exactly the Phase 1 result.
2. **The main bottleneck is shared hardware, not message passing.** The kernel is memory-bound, and all processes on one VM share the memory bandwidth and possibly physical cores. Communication volume is small (~306 KB per message). Most of the measured "comm" time is waiting for the slowest process.
3. **Weak scaling.** Efficiency falls to 0.55 at 4 processes for the same reason. Per-process compute time grows as more processes run, and processes that finish early wait in the reduction.
4. **MPI vs. OpenMP.** On one 4-core VM both level off at about 2–2.5×. Their order at 4 units changes between runs, so neither is clearly faster.
5. **What would improve scaling:**
   - running on more physical cores or **several nodes**, so the processes no longer share one memory bus;
   - reading less data per row: the CSV is parsed once, but the kernel still streams 5 columns per row;
   - pinning processes to separate physical cores.

## Deliverables (Member C)

| Deliverable | Where |
|---|---|
| Strong-scaling results and plot | Part 1, `results/phase2/strong_scaling.csv`, `plots/strong_scaling_graph.png` |
| Weak-scaling results and plot | Part 2, `results/phase2/weak_scaling.csv`, `plots/weak_scaling_graph.png` |
| MPI vs. OpenMP comparison | Part 3, `results/phase2/omp_baseline.csv` |
| Topology / data-flow diagram | `docs/phase2_member_A.md` (summary above) |
| Run scripts and hostfile | `scripts/phase2/run_member_c.sh`, `scripts/phase2/plot_member_c.py`, `scripts/phase2/hostfile` |
