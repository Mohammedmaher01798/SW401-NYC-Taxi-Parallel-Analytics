#!/bin/bash
# Strong Scaling: Fixed dataset, varying number of processes (1, 2, 4, 8)

DATA="../data/mock_data_1m.csv"
REPS=3
OUT="strong_scaling_results.csv"

echo "Procs,Time_sec" > $OUT

for P in 1 2 4 8; do
    echo "Running with $P processes..."
    # Run mpi_analytics with P processes, --reps 3, and parse the MPI_MEDIAN line
    mpirun -np $P ./mpi_analytics $DATA --reps $REPS | grep "MPI_MEDIAN" | awk -F',' -v p=$P '{print p","$3}' >> $OUT
done

cat $OUT
