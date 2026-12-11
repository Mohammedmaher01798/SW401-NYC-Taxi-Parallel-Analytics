/* ping_pong.c - Phase 2 (Member B): point-to-point latency vs. bandwidth.
 *
 * Rank 0 sends a message of n bytes to rank 1, rank 1 sends it straight back (one round trip).
 * For every size n = 1 B .. max_size (powers of two):
 *   - warm-up round trips (not timed)
 *   - RUNS timed runs; each run times ITERS back-to-back round trips and keeps the average round trip
 *     (one round trip of a small message is a few microseconds, too short to time on its own)
 *   - the reported value is the MEDIAN of the RUNS averages
 *
 * Output (rank 0, stdout):
 *   CONFIG,runs=..,max_size=..
 *   RAW,<bytes>,<run>,<iters>,<avg_rtt_us>
 *   SUMMARY,<bytes>,<median_rtt_us>,<one_way_us>,<bandwidth_MBps>     (one_way = rtt/2, MB = 1e6 bytes)
 *
 * Usage: mpirun -np 2 ./ping_pong [--runs 5] [--max-size 4194304]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mpi.h>

static int cmp_double(const void* a, const void* b) {
    double x = *(const double*)a, y = *(const double*)b;
    return (x > y) - (x < y);
}

static double median_of(double* v, int n) {
    qsort(v, (size_t)n, sizeof(double), cmp_double);
    return (n % 2) ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

/* enough round trips per run that one run takes well over the timer resolution */
static int iters_for(int bytes) {
    if (bytes <= 65536) return 1000;
    int it = (int)(64LL * 1024 * 1024 / bytes);   /* ~64 MB moved per direction per run */
    return it < 20 ? 20 : it;
}

static void round_trips(int rank, char* buf, int bytes, int iters) {
    for (int i = 0; i < iters; ++i) {
        if (rank == 0) {
            MPI_Send(buf, bytes, MPI_CHAR, 1, 0, MPI_COMM_WORLD);
            MPI_Recv(buf, bytes, MPI_CHAR, 1, 0, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
        } else {
            MPI_Recv(buf, bytes, MPI_CHAR, 0, 0, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
            MPI_Send(buf, bytes, MPI_CHAR, 0, 0, MPI_COMM_WORLD);
        }
    }
}

int main(int argc, char** argv) {
    int rank, size;
    MPI_Init(&argc, &argv);
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    MPI_Comm_size(MPI_COMM_WORLD, &size);

    if (size != 2) {
        if (rank == 0) fprintf(stderr, "Error: run with exactly 2 processes.\n");
        MPI_Finalize();
        return 1;
    }

    int runs = 5, max_size = 4 * 1024 * 1024;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--runs") && i + 1 < argc) runs = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--max-size") && i + 1 < argc) max_size = atoi(argv[++i]);
    }
    if (runs < 1) runs = 1;

    char* buffer = (char*)malloc((size_t)max_size);
    memset(buffer, 1, (size_t)max_size);
    double* t = (double*)malloc(sizeof(double) * (size_t)runs);

    if (rank == 0) printf("CONFIG,runs=%d,max_size=%d\n", runs, max_size);

    for (int bytes = 1; bytes <= max_size; bytes *= 2) {
        int iters = iters_for(bytes);
        round_trips(rank, buffer, bytes, iters / 10 + 1);          /* warm-up */
        for (int r = 0; r < runs; ++r) {
            MPI_Barrier(MPI_COMM_WORLD);
            double start = MPI_Wtime();
            round_trips(rank, buffer, bytes, iters);
            double avg = (MPI_Wtime() - start) / iters;          /* rank 0's clock: one full round trip */
            t[r] = avg;
            if (rank == 0) printf("RAW,%d,%d,%d,%.4f\n", bytes, r, iters, avg * 1e6);
        }
        if (rank == 0) {
            double rtt = median_of(t, runs);
            double one_way = rtt / 2.0;
            printf("SUMMARY,%d,%.4f,%.4f,%.2f\n", bytes, rtt * 1e6, one_way * 1e6, bytes / one_way / 1e6);
            fflush(stdout);
        }
    }

    free(t);
    free(buffer);
    MPI_Finalize();
    return 0;
}
