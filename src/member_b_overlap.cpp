// member_b_overlap.cpp - Phase 2 (Member B): communication/computation overlap on the real application step.
//
// Communication step: the binomial-tree reduction of the per-bin partial sums to rank 0 (Member A's
// tree_reduce_sum in mpi_analytics.cpp): 6384 bins x 6 doubles = 306,432 bytes per message.
//
// Every rank loads its byte range of the CSV, runs pass 1 (same arithmetic as aggregate_serial), packs its bins,
// and then times four variants of the SAME tree. At every tree step a rank takes part in, it also does one block
// of independent computation (work that does not need the incoming data):
//   comm_only    blocking Send/Recv, no computation                       -> cost of communication alone
//   comp_only    the same computation blocks, no communication            -> cost of computation alone
//   blocking     Send/Recv first, THEN the computation block               -> comm + comp, no overlap
//   nonblocking  Isend/Irecv, the computation block, then MPI_Wait         -> comm and comp can overlap
// blocking and nonblocking do exactly the same communication and the same computation, so their difference is
// the time hidden by overlap. The best possible nonblocking time is about max(comm_only, comp_only).
//
// Timing: one sample = average of --inner back-to-back tree reductions (one reduction is ~0.1-1 ms, too short to
// time alone), taken as the slowest rank (MPI_MAX). 1 warm-up, then --reps samples per variant (variants are
// interleaved), report the MEDIAN.
//
// Correctness: the blocking and nonblocking results are compared element by element on rank 0 (all 38,304
// doubles, must be identical), and the reduced bins give a CHECKSUM (trips, total_fare, total_revenue,
// hard_anomalies, max_fpm) to compare with the Phase 1 reference for the same file.
//
// Usage: mpirun -np P ./member_b_overlap <clean.csv> [--reps 5] [--inner 50] [--comp-iters 0,1,2,4,8,16]
#include <mpi.h>
#include <vector>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <algorithm>
#include "common.h"
#include "mpi_common.h"

static int g_rank = 0, g_size = 1;

static volatile double g_compute_sink = 0.0;

// independent work: does not read the data being reduced
static void independent_computation(const double* buf, int n, int iterations) {
    double local_sum = 0.0;
    for (int it = 0; it < iterations; ++it) {
        for (int i = 0; i < n; ++i) {
            double x = buf[i] + 1e-9;
            local_sum += std::sqrt(x) * std::cos(x * 0.001) + std::sin(x * 0.002);
        }
    }
    g_compute_sink += local_sum;
}

enum Mode { COMM_ONLY = 0, COMP_ONLY = 1, BLOCKING = 2, NONBLOCKING = 3 };
static const char* MODE_NAME[4] = {"comm_only", "comp_only", "blocking", "nonblocking"};

struct Work { const double* buf; int n; int iters; };

// binomial tree to rank 0; tmp must have v.size() elements
static void tree_reduce(std::vector<double>& v, std::vector<double>& tmp, Mode mode, const Work& w, int tag) {
    const int cnt = (int)v.size();
    for (int step = 1; step < g_size; step <<= 1) {
        if (g_rank % (2 * step) == step) {                    // send my partial sums to the parent, then done
            if (mode == COMM_ONLY) {
                MPI_Send(v.data(), cnt, MPI_DOUBLE, g_rank - step, tag, MPI_COMM_WORLD);
            } else if (mode == COMP_ONLY) {
                independent_computation(w.buf, w.n, w.iters);
            } else if (mode == BLOCKING) {
                MPI_Send(v.data(), cnt, MPI_DOUBLE, g_rank - step, tag, MPI_COMM_WORLD);
                independent_computation(w.buf, w.n, w.iters);
            } else {
                MPI_Request req;
                MPI_Isend(v.data(), cnt, MPI_DOUBLE, g_rank - step, tag, MPI_COMM_WORLD, &req);
                independent_computation(w.buf, w.n, w.iters);
                MPI_Wait(&req, MPI_STATUS_IGNORE);
            }
            return;
        }
        if (g_rank % (2 * step) == 0 && g_rank + step < g_size) {   // receive a child's sums and add them
            if (mode == COMM_ONLY) {
                MPI_Recv(tmp.data(), cnt, MPI_DOUBLE, g_rank + step, tag, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
                for (int i = 0; i < cnt; ++i) v[i] += tmp[i];
            } else if (mode == COMP_ONLY) {
                independent_computation(w.buf, w.n, w.iters);
            } else if (mode == BLOCKING) {
                MPI_Recv(tmp.data(), cnt, MPI_DOUBLE, g_rank + step, tag, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
                for (int i = 0; i < cnt; ++i) v[i] += tmp[i];
                independent_computation(w.buf, w.n, w.iters);
            } else {
                MPI_Request req;
                MPI_Irecv(tmp.data(), cnt, MPI_DOUBLE, g_rank + step, tag, MPI_COMM_WORLD, &req);
                independent_computation(w.buf, w.n, w.iters);
                MPI_Wait(&req, MPI_STATUS_IGNORE);
                for (int i = 0; i < cnt; ++i) v[i] += tmp[i];
            }
        }
    }
}

// one sample: average time of `inner` reductions, slowest rank
static double time_sample(const std::vector<double>& dbl, Mode mode, const Work& w, int inner) {
    std::vector<double> v = dbl, tmp(dbl.size());
    MPI_Barrier(MPI_COMM_WORLD);
    double t0 = MPI_Wtime();
    for (int k = 0; k < inner; ++k) tree_reduce(v, tmp, mode, w, 200 + (int)mode);
    double t = (MPI_Wtime() - t0) / inner, tmax = 0;
    MPI_Reduce(&t, &tmax, 1, MPI_DOUBLE, MPI_MAX, 0, MPI_COMM_WORLD);
    return tmax;
}

static std::vector<int> parse_list(const char* s) {
    std::vector<int> out;
    std::string str(s);
    size_t p = 0;
    while (p <= str.size()) {
        size_t q = str.find(',', p);
        if (q == std::string::npos) q = str.size();
        if (q > p) out.push_back(atoi(str.substr(p, q - p).c_str()));
        p = q + 1;
    }
    return out;
}

int main(int argc, char** argv) {
    MPI_Init(&argc, &argv);
    MPI_Comm_rank(MPI_COMM_WORLD, &g_rank);
    MPI_Comm_size(MPI_COMM_WORLD, &g_size);

    if (argc < 2) {
        if (g_rank == 0) fprintf(stderr, "usage: mpirun -np P %s <clean.csv> [--reps N] [--inner N] [--comp-iters a,b,c]\n", argv[0]);
        MPI_Finalize(); return 1;
    }
    const char* path = argv[1];
    int reps = 5, inner = 50;
    std::vector<int> comp_list = {0, 1, 2, 4, 8, 16, 32};
    for (int i = 2; i < argc; ++i) {
        if (!strcmp(argv[i], "--reps") && i + 1 < argc) reps = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--inner") && i + 1 < argc) inner = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--comp-iters") && i + 1 < argc) comp_list = parse_list(argv[++i]);
    }
    if (reps < 1) reps = 1;
    if (inner < 1) inner = 1;

    // ---- load my byte range and run pass 1 (identical arithmetic to aggregate_serial) ----
    long long span = 0;
    if (g_rank == 0) span = file_size_bytes(path);
    MPI_Bcast(&span, 1, MPI_LONG_LONG, 0, MPI_COMM_WORLD);
    if (span < 0) { if (g_rank == 0) fprintf(stderr, "cannot open %s\n", path); MPI_Finalize(); return 1; }

    long long b = span * g_rank / g_size, e = span * (g_rank + 1) / g_size;
    Data d;
    if (!load_csv_range(path, b, e, d)) { MPI_Finalize(); return 1; }

    Result loc;
    const size_t n = d.n;
    const uint16_t* B = d.bin.data();
    const float *D = d.dist.data(), *F = d.fare.data(), *TP = d.tip.data(), *TO = d.total.data();
    Bin* bins = loc.bins.data();
    uint64_t hard = 0; double maxf = 0;
    for (size_t i = 0; i < n; ++i) {
        double dist = D[i], fare = F[i];
        double fpm = fare / dist;
        Bin& bin = bins[B[i]];
        bin.trips += 1; bin.sum_dist += dist; bin.sum_fare += fare;
        bin.sum_total += TO[i]; bin.sum_tippct += 100.0 * TP[i] / fare;
        bin.sum_fpm += fpm; bin.sum_fpm2 += fpm * fpm;
        if (fpm > HARD_FPM) ++hard;
        if (fpm > maxf) maxf = fpm;
    }

    std::vector<double> dbl; std::vector<uint64_t> cnt;
    pack_bins(loc, dbl, cnt);

    const int comp_n = 4096;
    std::vector<double> comp_buf(comp_n);
    for (int i = 0; i < comp_n; ++i) comp_buf[i] = 0.5 + 0.001 * i;

    // ---- correctness: blocking vs nonblocking (all elements) + checksum of the reduced bins ----
    {
        Work w{comp_buf.data(), comp_n, 1};
        std::vector<double> v1 = dbl, v2 = dbl, tmp(dbl.size());
        tree_reduce(v1, tmp, BLOCKING, w, 100);
        tree_reduce(v2, tmp, NONBLOCKING, w, 101);
        std::vector<uint64_t> cnt_sum(cnt.size());
        MPI_Reduce(cnt.data(), cnt_sum.data(), (int)cnt.size(), MPI_UINT64_T, MPI_SUM, 0, MPI_COMM_WORLD);
        uint64_t hard_sum = 0; double maxf_all = 0;
        MPI_Reduce(&hard, &hard_sum, 1, MPI_UINT64_T, MPI_SUM, 0, MPI_COMM_WORLD);
        MPI_Reduce(&maxf, &maxf_all, 1, MPI_DOUBLE, MPI_MAX, 0, MPI_COMM_WORLD);
        if (g_rank == 0) {
            size_t mism = 0;
            for (size_t i = 0; i < v1.size(); ++i) if (v1[i] != v2[i]) ++mism;
            printf("SANITY,blocking_vs_nonblocking,elements=%zu,mismatched=%zu,%s\n",
                   v1.size(), mism, mism == 0 ? "PASS" : "FAIL");
            Result g; unpack_bins(v1, cnt_sum, g);
            double fare = 0, total = 0; uint64_t trips = 0;
            for (const Bin& x : g.bins) { trips += x.trips; fare += x.sum_fare; total += x.sum_total; }
            printf("CHECKSUM_PARTIAL,trips=%llu,total_fare=%.2f,total_revenue=%.2f,hard_anomalies=%llu,max_fpm=%.2f\n",
                   (unsigned long long)trips, fare, total, (unsigned long long)hard_sum, maxf_all);
        }
    }

    if (g_rank == 0)
        printf("CONFIG,procs=%d,reps=%d,inner=%d,comp_n=%d,msg_bytes=%zu\n",
               g_size, reps, inner, comp_n, dbl.size() * sizeof(double));

    // ---- timing ----
    for (int ci : comp_list) {
        Work w{comp_buf.data(), comp_n, ci};
        for (int m = 0; m < 4; ++m) time_sample(dbl, (Mode)m, w, inner);          // warm-up
        std::vector<double> t[4];
        for (int k = 0; k < reps; ++k)
            for (int m = 0; m < 4; ++m) {
                double s = time_sample(dbl, (Mode)m, w, inner);
                if (g_rank == 0) {
                    t[m].push_back(s);
                    printf("SAMPLE,comp_iters=%d,rep=%d,%s=%.3f_us\n", ci, k, MODE_NAME[m], s * 1e6);
                }
            }
        if (g_rank == 0) {
            double med[4];
            for (int m = 0; m < 4; ++m) med[m] = median(t[m]);
            double saved = med[BLOCKING] - med[NONBLOCKING];
            double pct = med[BLOCKING] > 0 ? 100.0 * saved / med[BLOCKING] : 0.0;
            double hideable = std::min(med[COMM_ONLY], med[COMP_ONLY]);   // most that overlap could save
            double hidden = hideable > 0 ? 100.0 * saved / hideable : 0.0;
            printf("RESULT,procs=%d,comp_iters=%d,comm_only_us=%.3f,comp_only_us=%.3f,blocking_us=%.3f,"
                   "nonblocking_us=%.3f,saved_us=%.3f,saved_pct=%.2f,hidden_pct_of_possible=%.1f\n",
                   g_size, ci, med[COMM_ONLY] * 1e6, med[COMP_ONLY] * 1e6, med[BLOCKING] * 1e6,
                   med[NONBLOCKING] * 1e6, saved * 1e6, pct, hidden);
            fflush(stdout);
        }
    }

    MPI_Finalize();
    return 0;
}
