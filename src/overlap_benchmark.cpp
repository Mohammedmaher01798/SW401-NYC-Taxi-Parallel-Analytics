// overlap_benchmark.cpp - A clean demonstration of communication/computation overlap.
// Sends a large buffer (default 10 MB) between ranks using blocking and non-blocking MPI,
// with a tunable independent computation in between. This isolates the effect of overlap
// from the application logic and makes it easy to see when overlap helps.

#include <mpi.h>
#include <vector>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>

static volatile double g_sink = 0.0;

static void independent_computation(double* buf, int n, int iters) {
    double s = 0.0;
    for (int it = 0; it < iters; ++it)
        for (int i = 0; i < n; ++i) {
            double x = buf[i] + 1e-9;
            s += std::sqrt(x) * std::cos(x * 0.001);
        }
    g_sink += s;
}

int main(int argc, char** argv) {
    MPI_Init(&argc, &argv);
    int rank, size;
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    MPI_Comm_size(MPI_COMM_WORLD, &size);
    if (size != 2) {
        if (rank == 0) fprintf(stderr, "Run with exactly 2 processes.\n");
        MPI_Finalize(); return 1;
    }

    // Config
    size_t n_elems = 10 * 1024 * 1024 / sizeof(double);   // 10 MB
    int comp_iters = 20;
    int reps = 10;
    if (argc > 1) comp_iters = atoi(argv[1]);
    if (argc > 2) n_elems = (size_t)atoll(argv[2]) / sizeof(double);

    std::vector<double> sendbuf(n_elems, 1.0);
    std::vector<double> recvbuf(n_elems, 0.0);
    std::vector<double> compbuf(4096, 0.5);
    for (int i = 0; i < 4096; ++i) compbuf[i] = 0.5 + 0.001 * i;

    // Warm-up
    if (rank == 0) { MPI_Send(sendbuf.data(), (int)n_elems, MPI_DOUBLE, 1, 0, MPI_COMM_WORLD); }
    else           { MPI_Recv(recvbuf.data(), (int)n_elems, MPI_DOUBLE, 0, 0, MPI_COMM_WORLD, MPI_STATUS_IGNORE); }

    std::vector<double> t_block, t_nonblock;

    for (int k = 0; k < reps; ++k) {
        MPI_Barrier(MPI_COMM_WORLD);

        // --- Blocking ---
        double t0 = MPI_Wtime();
        if (rank == 0) {
            MPI_Send(sendbuf.data(), (int)n_elems, MPI_DOUBLE, 1, 100, MPI_COMM_WORLD);
            independent_computation(compbuf.data(), 4096, comp_iters);
        } else {
            MPI_Recv(recvbuf.data(), (int)n_elems, MPI_DOUBLE, 0, 100, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
            independent_computation(compbuf.data(), 4096, comp_iters);
        }
        double t_block_local = MPI_Wtime() - t0;
        double t_block_max = 0;
        MPI_Reduce(&t_block_local, &t_block_max, 1, MPI_DOUBLE, MPI_MAX, 0, MPI_COMM_WORLD);
        if (rank == 0) t_block.push_back(t_block_max);

        MPI_Barrier(MPI_COMM_WORLD);

        // --- Non-blocking ---
        t0 = MPI_Wtime();
        if (rank == 0) {
            MPI_Request req;
            MPI_Isend(sendbuf.data(), (int)n_elems, MPI_DOUBLE, 1, 200, MPI_COMM_WORLD, &req);
            independent_computation(compbuf.data(), 4096, comp_iters);
            MPI_Wait(&req, MPI_STATUS_IGNORE);
        } else {
            MPI_Request req;
            MPI_Irecv(recvbuf.data(), (int)n_elems, MPI_DOUBLE, 0, 200, MPI_COMM_WORLD, &req);
            independent_computation(compbuf.data(), 4096, comp_iters);
            MPI_Wait(&req, MPI_STATUS_IGNORE);
        }
        double t_nb_local = MPI_Wtime() - t0;
        double t_nb_max = 0;
        MPI_Reduce(&t_nb_local, &t_nb_max, 1, MPI_DOUBLE, MPI_MAX, 0, MPI_COMM_WORLD);
        if (rank == 0) t_nonblock.push_back(t_nb_max);
    }

    if (rank == 0) {
        std::sort(t_block.begin(), t_block.end());
        std::sort(t_nonblock.begin(), t_nonblock.end());
        double mb = t_block[t_block.size() / 2];
        double mnb = t_nonblock[t_nonblock.size() / 2];
        printf("SIZE_BYTES,%zu,COMP_ITERS,%d,REPS,%d\n", n_elems * sizeof(double), comp_iters, reps);
        printf("BLOCKING_MEDIAN_SEC,%.6f\n", mb);
        printf("NONBLOCKING_MEDIAN_SEC,%.6f\n", mnb);
        printf("TIME_SAVED_SEC,%.6f\n", mb - mnb);
        printf("TIME_SAVED_PERCENT,%.2f\n", 100.0 * (mb - mnb) / mb);
        for (size_t i = 0; i < t_block.size(); ++i)
            printf("SAMPLE,%zu,blocking=%.6f,nonblocking=%.6f\n", i, t_block[i], t_nonblock[i]);
    }

    MPI_Finalize();
    return 0;
}
