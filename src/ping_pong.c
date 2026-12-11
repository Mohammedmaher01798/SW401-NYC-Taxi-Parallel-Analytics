#include <stdio.h>
#include <stdlib.h>
#include <mpi.h>

int main(int argc, char** argv) {
    int rank, size;
    MPI_Init(&argc, &argv);
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    MPI_Comm_size(MPI_COMM_WORLD, &size);

    if (size != 2) {
        if (rank == 0) printf("Error: Run with exactly 2 processes.\n");
        MPI_Finalize();
        return 0;
    }

    int max_size = 1048576; // 1 MB
    char *buffer = (char*)malloc(max_size);
    MPI_Status status;
    double start, end;

    // Print header for CSV
    if (rank == 0) {
        printf("Size_Bytes,Round_Trip_Time_Sec\n");
    }

    for (int size_msg = 1; size_msg <= max_size; size_msg *= 2) {
        // Warmup (to avoid first-time overhead)
        if (rank == 0) {
            MPI_Send(buffer, size_msg, MPI_CHAR, 1, 0, MPI_COMM_WORLD);
            MPI_Recv(buffer, size_msg, MPI_CHAR, 1, 0, MPI_COMM_WORLD, &status);
        } else if (rank == 1) {
            MPI_Recv(buffer, size_msg, MPI_CHAR, 0, 0, MPI_COMM_WORLD, &status);
            MPI_Send(buffer, size_msg, MPI_CHAR, 0, 0, MPI_COMM_WORLD);
        }

        // Actual measurement
        if (rank == 0) {
            start = MPI_Wtime();
            MPI_Send(buffer, size_msg, MPI_CHAR, 1, 0, MPI_COMM_WORLD);
            MPI_Recv(buffer, size_msg, MPI_CHAR, 1, 0, MPI_COMM_WORLD, &status);
            end = MPI_Wtime();
            printf("%d,%f\n", size_msg, end - start);
        } else if (rank == 1) {
            MPI_Recv(buffer, size_msg, MPI_CHAR, 0, 0, MPI_COMM_WORLD, &status);
            MPI_Send(buffer, size_msg, MPI_CHAR, 0, 0, MPI_COMM_WORLD);
        }
    }

    free(buffer);
    MPI_Finalize();
    return 0;
}
