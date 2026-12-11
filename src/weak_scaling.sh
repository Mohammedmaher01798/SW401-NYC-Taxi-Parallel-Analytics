#!/bin/bash
# Weak Scaling: Vary processes, and scale data size proportionally

REPS=3
OUT="weak_scaling_results.csv"
echo "Procs,Rows,Time_sec" > $OUT

# Base rows per rank
ROWS_PER_RANK=250000

for P in 1 2 4 8; do
    ROWS=$((P * ROWS_PER_RANK))
    echo "Running with $P processes, $ROWS rows..."
    
    # We use --rows-per-rank to limit the reading process to make it fair
    mpirun -np $P ./mpi_analytics ../data/mock_data_1m.csv --reps $REPS --rows-per-rank $ROWS_PER_RANK | grep "MPI_MEDIAN" | awk -F',' -v p=$P -v r=$ROWS '{print p","r","$3}' >> $OUT
done

cat $OUT
