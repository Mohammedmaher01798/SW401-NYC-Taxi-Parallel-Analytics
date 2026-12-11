// member_b_overlap.cpp - Phase 2 (Member B): Communication/Computation Overlap experiment.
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

static void independent_computation(double* buf, int n, int iterations) {
    double local_sum = 0.0;
    for (int it = 0; it < iterations; ++it) {
        for (int i = 0; i < n; ++i) {
            double x = buf[i] + 1e-9;
            local_sum += std::sqrt(x) * std::cos(x * 0.001) + std::sin(x * 0.002);
        }
    }
    g_compute_sink += local_sum;
}

static double blocking_tree_reduce(std::vector<double>& v, MPI_Datatype type, int tag) {
    double t0 = MPI_Wtime();
    std::vector<double> tmp(v.size());
    for (int step = 1; step < g_size; step <<= 1) {
        if (g_rank % (2 * step) == step) {
            MPI_Send(v.data(), (int)v.size(), type, g_rank - step, tag, MPI_COMM_WORLD);
            return MPI_Wtime() - t0;
        }
        if (g_rank % (2 * step) == 0 && g_rank + step < g_size) {
            MPI_Recv(tmp.data(), (int)tmp.size(), type, g_rank + step, tag, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
            for (size_t i = 0; i < v.size(); ++i) v[i] += tmp[i];
        }
    }
    return MPI_Wtime() - t0;
}

static double nonblocking_tree_reduce(std::vector<double>& v, MPI_Datatype type, int tag,
                                     double* comp_buf, int comp_n, int comp_iters) {
    double t0 = MPI_Wtime();
    std::vector<double> tmp(v.size());
    for (int step = 1; step < g_size; step <<= 1) {
        if (g_rank % (2 * step) == step) {
            MPI_Request send_req;
            MPI_Isend(v.data(), (int)v.size(), type, g_rank - step, tag, MPI_COMM_WORLD, &send_req);
            independent_computation(comp_buf, comp_n, comp_iters);
            MPI_Wait(&send_req, MPI_STATUS_IGNORE);
            return MPI_Wtime() - t0;
        }
        if (g_rank % (2 * step) == 0 && g_rank + step < g_size) {
            MPI_Request recv_req;
            MPI_Irecv(tmp.data(), (int)tmp.size(), type, g_rank + step, tag, MPI_COMM_WORLD, &recv_req);
            independent_computation(comp_buf, comp_n, comp_iters);
            MPI_Wait(&recv_req, MPI_STATUS_IGNORE);
            for (size_t i = 0; i < v.size(); ++i) v[i] += tmp[i];
        }
    }
    return MPI_Wtime() - t0;
}

int main(int argc, char** argv) {
    MPI_Init(&argc, &argv);
    MPI_Comm_rank(MPI_COMM_WORLD, &g_rank);
    MPI_Comm_size(MPI_COMM_WORLD, &g_size);

    if (argc < 2) {
        if (g_rank == 0) fprintf(stderr, "usage: mpirun -np P %s <clean.csv> [--reps N] [--comp-iters N]\n", argv[0]);
        MPI_Finalize(); return 1;
    }
    const char* path = argv[1];
    int reps = 5, comp_iters = 50;
    for (int i = 2; i < argc; ++i) {
        if (!strcmp(argv[i], "--reps") && i + 1 < argc) reps = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--comp-iters") && i + 1 < argc) comp_iters = atoi(argv[++i]);
    }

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
    std::vector<double> comp_buf(comp_n, 1.0);
    for (int i = 0; i < comp_n; ++i) comp_buf[i] = 0.5 + 0.001 * i;

    { std::vector<double> w = dbl; blocking_tree_reduce(w, MPI_DOUBLE, 100); }

    std::vector<double> t_block, t_nonblock;
    for (int k = 0; k < reps; ++k) {
        MPI_Barrier(MPI_COMM_WORLD);
        std::vector<double> v1 = dbl;
        double tb = blocking_tree_reduce(v1, MPI_DOUBLE, 200);
        double tb_max = 0;
        MPI_Reduce(&tb, &tb_max, 1, MPI_DOUBLE, MPI_MAX, 0, MPI_COMM_WORLD);
        if (g_rank == 0) t_block.push_back(tb_max);

        MPI_Barrier(MPI_COMM_WORLD);
        std::vector<double> v2 = dbl;
        double tnb = nonblocking_tree_reduce(v2, MPI_DOUBLE, 300, comp_buf.data(), comp_n, comp_iters);
        double tnb_max = 0;
        MPI_Reduce(&tnb, &tnb_max, 1, MPI_DOUBLE, MPI_MAX, 0, MPI_COMM_WORLD);
        if (g_rank == 0) t_nonblock.push_back(tnb_max);

        if (k == 0) {
            std::vector<double> diff(v1.size());
            for (size_t i = 0; i < v1.size(); ++i) diff[i] = std::fabs(v1[i] - v2[i]);
            double max_diff = 0;
            MPI_Reduce(diff.data(), &max_diff, 1, MPI_DOUBLE, MPI_MAX, 0, MPI_COMM_WORLD);
            if (g_rank == 0) printf("SANITY,blocking_vs_nonblocking,max_abs_diff=%.3e,%s\n", max_diff, max_diff < 1e-9 ? "PASS" : "FAIL");
        }
    }

    if (g_rank == 0) {
        double mb = median(t_block), mnb = median(t_nonblock);
        double saved = mb - mnb, pct = (mb > 0) ? (100.0 * saved / mb) : 0.0;
        printf("CONFIG,procs=%d,reps=%d,comp_iters=%d,comp_n=%d\n", g_size, reps, comp_iters, comp_n);
        printf("BLOCKING_MEDIAN_SEC,%.6f\n", mb);
        printf("NONBLOCKING_MEDIAN_SEC,%.6f\n", mnb);
        printf("TIME_SAVED_SEC,%.6f\n", saved);
        printf("TIME_SAVED_PERCENT,%.2f\n", pct);
        for (size_t i = 0; i < t_block.size(); ++i)
            printf("SAMPLE,%zu,blocking=%.6f,nonblocking=%.6f\n", i, t_block[i], t_nonblock[i]);
    }
    MPI_Finalize();
    return 0;
}
