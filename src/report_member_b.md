# Communication Experiments Report

## Overview
This report covers the communication experiments, focusing on two parts:
1. **Latency vs. Bandwidth (Ping-Pong Experiment)**
2. **Communication/Computation Overlap (Blocking vs. Non-blocking)**

All experiments were conducted on a Kali Linux VM using MPICH. The code for the experiments is included in the `src/` directory.

---

## Part 1: Latency vs. Bandwidth (Ping-Pong)

### 1. Experiment Setup
- **Code:** `ping_pong.c` (located in the project root or `src/`).
- **Execution:** `mpirun -np 2 ./ping_pong > ping_results.csv`
- **Measurement:** Round-Trip Time (RTT) for message sizes ranging from 1 byte to 1 MB.

### 2. Results and Graph
The results are plotted in `plots/ping_pong_graph.png`:

![Ping-Pong Graph](../plots/ping_pong_graph.png)

### 3. Analysis: Latency vs. Bandwidth Regions

From the graph (log-log scale), we can identify two distinct regions:

- **Latency-Dominated Region (1 byte – 4 KB):**
  - The RTT is nearly constant (around \(10^{-5}\) to \(10^{-4}\) seconds), regardless of message size.
  - In this region, the **network latency** (the time it takes for a message to travel from one process to another) dominates. The actual data transfer time is negligible because the messages are too small to saturate the bandwidth.
  - **Observation:** There is a spike at 4096 bytes (~0.000383 s), likely due to OS context switching or buffer management overhead.

- **Bandwidth-Dominated Region (8 KB – 1 MB):**
  - The RTT increases linearly with the message size.
  - In this region, the **network bandwidth** (the maximum rate of data transfer) dominates. The latency becomes a small constant added to the transfer time.
  - **Observation:** At 1 MB, the RTT reaches ~0.000246 seconds, reflecting the time needed to transfer 1 MB over the virtual network.

### 4. Relevance to Our Application
In Member A's MPI implementation, the communication step (tree reduction of bins) transfers approximately **300 KB** of data per rank. According to our Ping-Pong results, this falls in the **Bandwidth-Dominated region**. Therefore, optimizing the communication step should focus on reducing the amount of data transferred (e.g., using `MPI_Reduce` with custom reductions or packing data more efficiently) rather than trying to reduce latency.

---

## Part 2: Communication/Computation Overlap

### 1. Selected Communication Step
We selected the **tree reduction** step from Member A's `mpi_analytics.cpp` (function `tree_reduce_sum`). This step combines the per-bin partial sums from all ranks into rank 0 using a binomial tree of `MPI_Send`/`MPI_Recv`.

### 2. Non-Blocking Implementation
We implemented a non-blocking version using `MPI_Isend` and `MPI_Irecv`, followed by `MPI_Wait`. While the communication is in progress, each rank performs **independent computation** (a heavy loop of `sqrt`, `cos`, and `sin` on a private buffer). The code is in `src/member_b_overlap.cpp`.

### 3. Experimental Results

We ran two sets of experiments:

#### (A) On Member A's Actual Data (Mock CSV, 10,000 rows)
- **Code:** `member_b_overlap.cpp`
- **Execution:** `mpirun -np 4 ./member_b_overlap ../data/mock_data.csv --comp-iters N`

| Comp Iterations | Blocking (s) | Non-blocking (s) | Time Saved (%) |
|-----------------|--------------|-------------------|----------------|
| 5               | 0.000699     | 0.002164          | **-209.76%**   |
| 10              | 0.000421     | 0.001885          | **-347.65%**   |
| 50              | 0.001232     | 0.013557          | **-1000.35%**  |

**Conclusion:** In this case, the non-blocking version is significantly **slower**. Why?
- The communication size (300 KB of bins) is too small, and the tree reduction takes only microseconds.
- The independent computation (even with 5 iterations) takes longer than the communication itself.
- The overhead of managing `MPI_Request` and `MPI_Wait` outweighs any potential benefit.

#### (B) Isolated Benchmark (10 MB Message)
To demonstrate that overlap *can* work, we designed a standalone benchmark (`overlap_benchmark.cpp`) that sends a large 10 MB buffer between two ranks.

- **Execution:** `mpirun -np 2 ./overlap_benchmark <comp_iters>`

| Comp Iterations | Blocking (s) | Non-blocking (s) | Time Saved (%) |
|-----------------|--------------|-------------------|----------------|
| 5               | 0.002056     | 0.002094          | **-1.82%**     |
| 20              | 0.002365     | 0.002327          | **+1.62%**     |
| 50              | 0.003379     | 0.003114          | **+7.82%**     |
| 200             | 0.010443     | 0.010258          | **+1.77%**     |

**Conclusion:** With a large message, the non-blocking version becomes faster when the computation is substantial enough to hide the communication time.

### 4. Visualization
The graph `plots/overlap_benchmark_graph.png` shows the trade-off:

![Overlap Graph](../plots/overlap_benchmark_graph.png)

- **Left:** Blocking vs. Non-blocking time.
- **Right:** Time saved (%). The peak is at **`comp_iters = 50`** with **7.82% improvement**.

### 5. Analysis of Overlap
The key finding is that **overlap is beneficial only when the communication time and computation time are balanced**:
- If computation is too short (e.g., `comp_iters = 5`), the overhead of non-blocking MPI dominates.
- If computation is too long (e.g., `comp_iters = 200`), communication is fully hidden, but the total time is dominated by computation, so the percentage improvement decreases.
- The **sweet spot** is when computation is roughly equal to the communication time (around `comp_iters = 50` in our benchmark).

---

## Deliverables Summary (Member B)

| Deliverable | Status |
|-------------|--------|
| Ping-pong experiment code (`ping_pong.c`) |  Done |
| Latency vs. message-size graph (`plots/ping_pong_graph.png`) |  Done |
| Non-blocking MPI implementation (`member_b_overlap.cpp`) |  Done |
| Blocking vs. non-blocking performance comparison (table above) |  Done |
| Explanation of communication overhead and overlap (this report) |  Done |

---

## Conclusion
- **Ping-Pong:** Identified the latency-dominated and bandwidth-dominated regions, confirming that Member A's communication step lies in the bandwidth-dominated region.
- **Overlap:** Demonstrated that non-blocking communication can save up to **7.82%** of time when computation and communication are balanced. However, for small messages, the overhead outweighs the benefit, explaining why Member A's original blocking implementation is appropriate for the current data size.
