# Phase 2 – Member B: Communication Experiments

This part measures the cost of communication in our MPI program and tests whether it can be hidden behind computation:

1. **Latency vs. bandwidth** (ping-pong between two ranks).
2. **Communication/computation overlap** (blocking vs. non-blocking MPI) on the real communication step of Member A's program, plus a standalone 10 MB benchmark.

## Environment and how to reproduce

- Kali Linux VM (kernel 7.2.15), 4 vCPUs, GCC 16.2.0, Open MPI 6.0.0rc2. All ranks run on **one machine**, so messages go through **shared memory**, not a network.
- One command builds everything, runs all experiments and writes the result files:

```
bash scripts/phase2/run_member_b.sh          # results -> results/phase2/
python3 scripts/phase2/plot_member_b.py       # plots   -> plots/
```

| File | Content |
|---|---|
| `src/ping_pong.c` | ping-pong experiment |
| `src/member_b_overlap.cpp` | blocking vs. non-blocking tree reduction on the real data |
| `src/overlap_benchmark.cpp` | standalone 10 MB blocking vs. non-blocking benchmark |
| `results/phase2/pingpong_raw.log`, `pingpong_summary.csv` | ping-pong raw runs and medians |
| `results/phase2/overlap_app_raw.log`, `overlap_app_summary.csv` | overlap on the real tree reduction |
| `results/phase2/overlap_bench_raw.log`, `overlap_bench_summary.csv` | 10 MB benchmark |
| `results/phase2/member_b_run.log` | full console output of the run |

All numbers below are copied from these files.

---

## Part 1: Latency vs. bandwidth (ping-pong)

### Method
Rank 0 sends a message of *n* bytes to rank 1, which sends it straight back (one round trip, RTT). For every size from 1 B to 4 MB (powers of two):

- warm-up round trips are run first and not timed;
- one run times many back-to-back round trips (1000 for sizes up to 64 KB, fewer for larger sizes) and keeps the average, because a single round trip of a small message takes well under a microsecond;
- this is repeated in **5 runs**, and the **median** is reported.

One-way time = RTT / 2. Bandwidth = *n* / one-way time (MB = 10⁶ bytes).

### Results (`results/phase2/pingpong_summary.csv`)

| Size | One-way time (µs) | Bandwidth (MB/s) |
|---:|---:|---:|
| 1 B | 0.255 | 3.9 |
| 64 B | 0.280 | 228.6 |
| 1 KB | 0.662 | 1,547.7 |
| 2 KB | 0.773 | 2,648.5 |
| 4 KB | 3.718 | 1,101.7 |
| 16 KB | 5.836 | 2,807.3 |
| 64 KB | 12.296 | 5,329.9 |
| 256 KB | 36.732 | 7,136.7 |
| 512 KB | 67.928 | 7,718.3 |
| 1 MB | 143.313 | 7,316.7 |
| 4 MB | 646.954 | 6,483.2 |

![Ping-pong](../plots/ping_pong_graph.png)

### Analysis
- **Latency-dominated region (1 B – 2 KB).** The one-way time stays between 0.20 and 0.77 µs while the size grows 2048×. The fixed cost of a message dominates, and the bandwidth is far below its peak.
- **Jump at 4 KB.** The one-way time jumps from 0.77 µs (2 KB) to 3.72 µs (4 KB), and the bandwidth drops. This step is most likely Open MPI's shared-memory transport switching from its small-message ("eager") protocol to its large-message protocol, which adds a handshake. The jump appears in every one of the 5 runs (RTT 1.29–1.81 µs at 2 KB vs. 7.05–8.00 µs at 4 KB), so it is not noise.
- **Bandwidth-dominated region (from about 16 KB).** The time grows almost linearly with size, and the bandwidth climbs to a peak of about **7.7 GB/s at 512 KB**. Above that it falls to 6.0–6.5 GB/s at 2–4 MB, probably because the messages no longer fit in the CPU caches.
- **What this means for our program.** Member A's tree reduction sends one message of 6384 bins × 6 doubles = **306,432 bytes** per tree step. That size lies between 256 KB (36.7 µs) and 512 KB (67.9 µs), deep in the bandwidth-dominated region. The fixed latency (~0.25 µs) is less than 1% of the transfer time. To make this step cheaper you would send **fewer bytes** (for example, skip empty bins, or send counts and sums as smaller types). Reducing the number of messages would barely help.

---

## Part 2: Communication/computation overlap

### 2.1 The selected communication step
We use the **binomial-tree reduction** of the per-bin partial sums to rank 0 (`tree_reduce_sum` in Member A's `mpi_analytics.cpp`, used with `--reduce p2p`). With 4 ranks the tree has 2 steps: ranks 1 and 3 send to 0 and 2, then rank 2 sends to 0.

`member_b_overlap.cpp` loads the real data (`data/clean_full.csv`, 23,592,248 rows) with Member A's byte-range loader and runs pass 1. Each rank then times four versions of the same tree. At every tree step a rank takes part in, it also does one block of **independent computation**: a loop of `sqrt`/`cos`/`sin` on a private buffer that does not use the incoming data. The amount of work is set by `comp_iters`.

| Variant | What it does |
|---|---|
| `comm_only` | blocking `MPI_Send`/`MPI_Recv`, no computation |
| `comp_only` | the same computation blocks, no communication |
| `blocking` | `MPI_Send`/`MPI_Recv` first, **then** the computation (no overlap) |
| `nonblocking` | `MPI_Isend`/`MPI_Irecv`, then the computation, then `MPI_Wait` (overlap possible) |

`blocking` and `nonblocking` do **exactly the same communication and the same computation**, so any difference between them is time hidden by overlap. The most overlap can save is the smaller of `comm_only` and `comp_only`.

**Timing.**
- One sample is the average of 50 back-to-back reductions, taken from the slowest rank.
- After a warm-up, 5 samples are taken per variant, with the variants interleaved, and the median is reported.

**Correctness.**
- The blocking and non-blocking results were compared on all 38,304 doubles: `mismatched=0, PASS`.
- The reduced bins reproduce the Phase 1 reference for `clean_full.csv` exactly: trips=23592248, total_fare=460207047.62, total_revenue=674674397.89, hard_anomalies=51792, max_fpm=257989.08 (`CHECK,phase1_reference,PASS`).

### 2.2 Results on the real tree reduction (4 ranks, `results/phase2/overlap_app_summary.csv`)

| comp_iters | comm only (µs) | comp only (µs) | blocking (µs) | non-blocking (µs) | saved |
|---:|---:|---:|---:|---:|---:|
| 0 | 134.8 | 0.0 | 130.3 | 131.1 | −0.6% |
| 1 | 138.5 | 242.8 | 367.9 | 376.9 | −2.4% |
| 2 | 130.2 | 466.9 | 561.0 | 590.7 | −5.3% |
| 4 | 130.9 | 759.1 | 806.6 | 946.8 | −17.4% |
| 8 | 111.0 | 1399.9 | 1777.3 | 1650.9 | +7.1% |
| 16 | 101.8 | 2918.6 | 2878.6 | 2629.7 | +8.6% |
| 32 | 150.0 | 5306.9 | 6868.6 | 6603.7 | +3.9% |

![Overlap on the tree reduction](../plots/overlap_app_graph.png)

**What the numbers show:**
- **No measurable gain where overlap should help most.** When computation and communication take similar time (comp_iters 1–4), non-blocking is not faster: it is 2–17% slower.
- **The gains at 8–32 iterations are not real overlap.** The "saved" time there (126–265 µs) is larger than the whole communication time (102–150 µs). Overlap cannot hide more time than the communication takes, so these differences come from measurement noise.
- **The noise is large.** The same `comm_only` operation measures anywhere from 101.8 to 150.0 µs across the rows. Within one setting the samples also spread widely: at comp_iters=16, `comp_only` ranges from 2316 to 3726 µs over its 5 samples.

**Why there is no overlap here.**
1. **Copying the data is CPU work.** All ranks are on one machine, so a "message" is a memory copy done by a CPU core, not by a network card. There is no separate hardware that could move the data while the core computes.
2. **Data only moves inside MPI calls.** The message is 306 KB, far above the ~4 KB protocol switch seen in Part 1. For messages that large, Open MPI moves the data only when the program is inside an MPI call. Without an asynchronous progress thread, little or nothing moves during the computation, and the copy happens in `MPI_Wait` after it. The total time stays about comm + comp, the same as blocking.
3. **Communication is a small share of the time.** Communication takes only ~0.1 ms. For our real program, pass 1 on the full data takes much longer than that (Member A's hybrid results report ~63–69 ms per full run on 4 cores). Even perfect overlap could save only a small fraction.

### 2.3 Standalone benchmark: 10 MB message, 2 ranks (`results/phase2/overlap_bench_summary.csv`)
`overlap_benchmark.cpp` sends one 10 MB buffer from rank 0 to rank 1, with the computation either after a blocking send/receive or between `MPI_Isend`/`MPI_Irecv` and `MPI_Wait`. It reports the median of 10 repetitions.

| comp_iters | blocking (ms) | non-blocking (ms) | saved |
|---:|---:|---:|---:|
| 0 | 1.831 | 1.888 | −3.1% |
| 5 | 2.882 | 2.571 | +10.8% |
| 20 | 3.335 | 3.058 | +8.3% |
| 50 | 4.978 | 5.065 | −1.7% |
| 100 | 7.808 | 7.117 | +8.9% |
| 200 | 14.838 | 10.091 | +32.0% |

![Overlap benchmark](../plots/overlap_benchmark_graph.png)

**Reading these numbers:**
- Non-blocking was faster in 4 of the 6 settings, but there is no steady trend: it is −1.7% at 50 iterations, between +8.3% and +8.9%.
- **The time with no computation (1.83 ms) is the most overlap could save.** At 200 iterations the measured saving (4.75 ms) is more than twice that, so most of it cannot be overlap.
- The raw samples at 200 iterations spread from 9.4 to 17.8 ms for blocking and from 8.4 to 20.0 ms for non-blocking.
- On a 4-vCPU virtual machine, noise of this size is as large as the effect being measured. The benchmark is consistent with *some* partial overlap for large messages, but it does not show a clear, repeatable gain.

---

## Conclusions

1. **Latency vs. bandwidth.** On this machine the fixed cost of a message is about 0.25 µs (one way), and the bandwidth peaks at about 7.7 GB/s at 512 KB. There is a clear protocol step at 4 KB. Our reduction message (306 KB) is in the bandwidth-dominated region, so the way to cut communication cost is to send fewer bytes, not fewer messages.
2. **Overlap.** Replacing the blocking tree reduction with `MPI_Isend`/`MPI_Irecv` + `MPI_Wait` gave **no measurable improvement** on the real program. The differences we measured are within the noise, and some are larger than the communication time itself. The reasons:
   - single-node communication is a memory copy done by the same CPU cores;
   - Open MPI moves large messages only inside MPI calls;
   - the communication is already small (~0.1 ms) compared with the computation.
3. **When overlap would help.** Overlap pays off when a network card can move data independently of the CPU, for example between nodes, or with an MPI progress thread. It also needs the communication time to be comparable to the computation time. On a real multi-node cluster this experiment should be repeated, because there the communication time and the hardware support for overlap are both larger.

## Deliverables (Member B)

| Deliverable | Where |
|---|---|
| Ping-pong experiment code | `src/ping_pong.c` |
| Latency and bandwidth vs. message size graph | `plots/ping_pong_graph.png` |
| Non-blocking implementation of the tree reduction | `src/member_b_overlap.cpp` |
| Blocking vs. non-blocking comparison | §2.2, §2.3, `plots/overlap_app_graph.png`, `plots/overlap_benchmark_graph.png` |
| Explanation of communication overhead and overlap | this document |
