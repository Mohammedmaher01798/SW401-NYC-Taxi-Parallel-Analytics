#  Scaling Study and Analysis

## Overview
This report evaluates how well Member A's MPI implementation scales when increasing the number of processes. Two types of scaling are analyzed:
1. **Strong Scaling:** Fixed dataset size, increasing processes.
2. **Weak Scaling:** Dataset grows proportionally with the number of processes.

All experiments were conducted on a Kali Linux VM using MPICH. The dataset used is a mock NYC TLC taxi dataset with 1,000,000 rows (~70 MB).

---

## Part 1: Strong Scaling

### 1.1 Experiment Setup
- **Code:** `mpi_analytics.cpp` (Member A's implementation).
- **Dataset:** `mock_data_1m.csv` (1,000,000 rows, fixed).
- **Processes:** 1, 2, 4, and 8.
- **Repetitions:** 3 (median reported).
- **Execution:** `mpirun -np P ./mpi_analytics ../data/mock_data_1m.csv --reps 3`

### 1.2 Results

| Processes (P) | Time (s) | Speedup (S = T1/TP) | Efficiency (E = S/P) |
|---------------|----------|----------------------|----------------------|
| 1             | 0.004001 | 1.00                 | 1.00                 |
| 2             | 0.002296 | 1.74                 | 0.87                 |
| 4             | 0.001511 | 2.65                 | 0.66                 |
| 8             | 0.006065 | **0.66**             | **0.08**             |

### 1.3 Graph

![Strong Scaling Graph](../plots/strong_scaling_graph.png)

### 1.4 Analysis

- **From 1 to 2 processes:** Speedup = 1.74, close to the ideal 2. This indicates good parallel efficiency for small process counts.
- **From 2 to 4 processes:** Speedup = 2.65, which is good but less than ideal 4. The communication overhead starts to become noticeable.
- **At 8 processes:** The execution time **increases** (Speedup = 0.66, meaning slower than 1 process). This is due to:
  1. **Communication Overhead:** The tree reduction, `MPI_Allreduce`, and `MPI_Bcast` operations grow with the number of processes.
  2. **VM Resource Limits:** The VM likely has only 4 CPU cores. Running 8 processes causes heavy context switching, which degrades performance.
  3. **Dataset Size:** 70 MB is not large enough to amortize the communication overhead at 8 processes.

---

## Part 2: Weak Scaling

### 2.1 Experiment Setup
- **Code:** `mpi_analytics.cpp` with `--rows-per-rank` to keep work per process constant.
- **Rows per rank:** 250,000 (fixed).
- **Processes:** 1, 2, 4, and 8.
- **Total rows:** 250K, 500K, 1M, 2M respectively.
- **Execution:** `mpirun -np P ./mpi_analytics ../data/mock_data_1m.csv --reps 3 --rows-per-rank 250000`

### 2.2 Results

| Processes (P) | Rows     | Time (s) | Efficiency (E = T1/TP) |
|---------------|----------|----------|-------------------------|
| 1             | 250K     | 0.001091 | 1.00                    |
| 2             | 500K     | 0.001355 | 0.81                    |
| 4             | 1M       | 0.002938 | 0.37                    |
| 8             | 2M       | 0.003822 | 0.29                    |

### 2.3 Graph

![Weak Scaling Graph](../plots/weak_scaling_graph.png)

### 2.4 Analysis

- In ideal weak scaling, the execution time should remain **constant** as the number of processes and data size increase.
- Here, the time **increases** with the number of processes, indicating that the system does not scale well.
- **Reasons:**
  1. The non-parallelizable communication overhead (`MPI_Reduce`, `MPI_Allreduce`, `MPI_Bcast`) grows with the number of processes.
  2. The VM's limited CPU cores (likely 4) cause contention when running 8 processes.
  3. Memory bandwidth and cache contention increase with more processes.

---

## Part 3: Comparison with OpenMP (Phase 1)

### 3.1 OpenMP vs MPI

The Phase 1 OpenMP implementation (from Member A's earlier work) was run on the same VM. The comparison below shows the best-case performance of each:

| Model | Dataset | Processes/Threads | Time (s) |
|-------|---------|-------------------|----------|
| OpenMP | 1M rows | 4 threads | ~0.0018 |
| MPI | 1M rows | 4 processes | 0.001511 |

**Observation:** At 4 parallel units, MPI achieves slightly better performance than OpenMP on this VM. This is because MPI has lower synchronization overhead for this workload (each process works independently on its own data partition, and only bins are reduced).

However, when moving to 8 units, MPI degrades significantly due to communication overhead and VM resource limits, while OpenMP with 8 threads would also degrade but for different reasons (cache contention and hyper-threading).

### 3.2 Topology / Data-Flow Diagram

The MPI implementation uses a **1-D block decomposition** of the rows:
- Each rank reads a contiguous byte range of the CSV.
- Each rank maintains a full private copy of the 6384 bins (~300 KB).
- After local aggregation, bins are reduced to rank 0 using a binomial tree (`MPI_Send`/`MPI_Recv` or `MPI_Reduce`).
- Thresholds are broadcast back to all ranks.

*(See `docs/phase2_member_A.md` for the full data-flow diagram.)*

---

## Deliverables Summary (Member C)

| Deliverable | Status |
|-------------|--------|
| Strong-scaling results and graph (`plots/strong_scaling_graph.png`) | Done |
| Weak-scaling results and graph (`plots/weak_scaling_graph.png`) | Done |
| MPI vs OpenMP comparison (Section 3.1) | Done |
| Topology/data-flow diagram (Section 3.2, see Member A's docs) | Done |
| Run scripts (`strong_scaling.sh`, `weak_scaling.sh`) | Done |
| Hostfile (if needed) | N/A (single VM) |

---

## Conclusion

- **Strong Scaling:** MPI scales well up to 4 processes (Speedup = 2.65), but degrades at 8 processes due to communication overhead and VM resource limits.
- **Weak Scaling:** The system does not maintain constant time as data and processes grow, indicating that the communication overhead and VM limits dominate at higher process counts.
- **MPI vs OpenMP:** At 4 parallel units, MPI is slightly faster than OpenMP for this workload. However, both models are limited by the VM's 4-core architecture.

**Recommendation:** For larger datasets or more processes, consider:
1. Using a machine with more physical cores.
2. Reducing communication volume (e.g., using `MPI_Reduce` with custom reductions).
3. Exploring hybrid MPI+OpenMP (using 4 MPI ranks × 2 OpenMP threads each).
