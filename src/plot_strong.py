import matplotlib.pyplot as plt
import csv

procs = []
times = []

with open('strong_scaling_results.csv', 'r') as f:
    reader = csv.DictReader(f)
    for row in reader:
        procs.append(int(row['Procs']))
        times.append(float(row['Time_sec']))

# Compute speedup and efficiency
t1 = times[0]
speedup = [t1 / t for t in times]
efficiency = [s / p for s, p in zip(speedup, procs)]

fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(14, 5))

# Plot 1: Execution Time
ax1.plot(procs, times, marker='o', color='red', label='Measured Time')
ax1.plot(procs, [t1/p for p in procs], marker='s', linestyle='--', color='blue', label='Ideal Time (T1/p)')
ax1.set_xlabel('Number of Processes')
ax1.set_ylabel('Execution Time (seconds)')
ax1.set_title('Strong Scaling: Execution Time')
ax1.set_xticks(procs)
ax1.legend()
ax1.grid(True)

# Plot 2: Speedup
ax2.plot(procs, speedup, marker='o', color='green', label='Measured Speedup')
ax2.plot(procs, procs, marker='s', linestyle='--', color='orange', label='Ideal Speedup (p)')
ax2.set_xlabel('Number of Processes')
ax2.set_ylabel('Speedup (S = T1/Tp)')
ax2.set_title('Strong Scaling: Speedup')
ax2.set_xticks(procs)
ax2.legend()
ax2.grid(True)

plt.tight_layout()
plt.savefig('../plots/strong_scaling_graph.png', dpi=300)
print("Saved: ../plots/strong_scaling_graph.png")
