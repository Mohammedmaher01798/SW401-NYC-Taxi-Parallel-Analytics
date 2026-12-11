import matplotlib.pyplot as plt
import csv

procs = []
rows = []
times = []

with open('weak_scaling_results.csv', 'r') as f:
    reader = csv.DictReader(f)
    for row in reader:
        procs.append(int(row['Procs']))
        rows.append(int(row['Rows']))
        times.append(float(row['Time_sec']))

fig, ax = plt.subplots(figsize=(8, 5))

ax.plot(procs, times, marker='o', color='purple', label='Measured Time')
ax.axhline(y=times[0], color='red', linestyle='--', label='Ideal Time (Constant)')
ax.set_xlabel('Number of Processes')
ax.set_ylabel('Execution Time (seconds)')
ax.set_title('Weak Scaling: Execution Time (Data grows with Processes)')
ax.set_xticks(procs)
ax.legend()
ax.grid(True)

plt.tight_layout()
plt.savefig('../plots/weak_scaling_graph.png', dpi=300)
print("Saved: ../plots/weak_scaling_graph.png")
