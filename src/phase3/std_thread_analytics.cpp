// std_thread_analytics.cpp - a small C++17 std::thread implementation of the
// existing NYC Taxi zone/hour aggregation. This supplements the required
// Serial/OpenMP/MPI/Hadoop comparison and demonstrates a fourth programming
// model listed in the SW401 project description.
//
// Build: g++ -O3 -pthread -std=c++17 src/phase3/std_thread_analytics.cpp -o bin/phase3/std_thread_analytics
// Run:   bin/phase3/std_thread_analytics data/sample_100mb.csv 4 3 results/phase3/std_thread.csv

#include "../common.h"  // Reuse the official Phase 1 data model and result helpers.

#include <thread>

// Exact serial reference arithmetic from src/sequential.cpp, kept local so this
// optional model can be built as one source file against the existing common.h.
static void aggregate_serial_reference(const Data& data, Result& result) {
    result = Result();
    const size_t n = data.n;
    const uint16_t* bins = data.bin.data();
    const float* distances = data.dist.data();
    const float* fares = data.fare.data();
    const float* tips = data.tip.data();
    const float* totals = data.total.data();

    for (size_t i = 0; i < n; ++i) {
        const double distance = distances[i];
        const double fare = fares[i];
        const double fpm = fare / distance;
        Bin& bin = result.bins[bins[i]];
        bin.trips += 1;
        bin.sum_dist += distance;
        bin.sum_fare += fare;
        bin.sum_total += totals[i];
        bin.sum_tippct += 100.0 * tips[i] / fare;
        bin.sum_fpm += fpm;
        bin.sum_fpm2 += fpm * fpm;
        if (fpm > HARD_FPM) ++result.hard_anomalies;
        if (fpm > result.max_fpm) result.max_fpm = fpm;
    }
    result.total_trips = static_cast<uint64_t>(n);

    std::vector<double> thresholds;
    compute_thresholds(result, thresholds);
    for (size_t i = 0; i < n; ++i) {
        const double fpm = static_cast<double>(fares[i]) /
                           static_cast<double>(distances[i]);
        if (fpm > thresholds[bins[i]]) ++result.bins[bins[i]].anomalies;
    }
}

static void aggregate_with_std_threads(const Data& data, Result& output, int thread_count) {
    const size_t n = data.n;
    if (thread_count < 1) thread_count = 1;
    if (n > 0 && static_cast<size_t>(thread_count) > n) {
        thread_count = static_cast<int>(n);
    }

    const uint16_t* bins = data.bin.data();
    const float* distances = data.dist.data();
    const float* fares = data.fare.data();
    const float* tips = data.tip.data();
    const float* totals = data.total.data();

    // Each thread writes to its own Result, so no lock or atomic is needed.
    std::vector<Result> partial(static_cast<size_t>(thread_count));
    std::vector<std::thread> workers;
    workers.reserve(static_cast<size_t>(thread_count));

    for (int t = 0; t < thread_count; ++t) {
        const size_t begin = n * static_cast<size_t>(t) / static_cast<size_t>(thread_count);
        const size_t end = n * static_cast<size_t>(t + 1) / static_cast<size_t>(thread_count);
        workers.emplace_back([&, t, begin, end]() {
            Result& local = partial[static_cast<size_t>(t)];
            for (size_t i = begin; i < end; ++i) {
                const double distance = distances[i];
                const double fare = fares[i];
                const double fpm = fare / distance;
                Bin& bin = local.bins[bins[i]];
                bin.trips += 1;
                bin.sum_dist += distance;
                bin.sum_fare += fare;
                bin.sum_total += totals[i];
                bin.sum_tippct += 100.0 * tips[i] / fare;
                bin.sum_fpm += fpm;
                bin.sum_fpm2 += fpm * fpm;
                if (fpm > HARD_FPM) ++local.hard_anomalies;
                if (fpm > local.max_fpm) local.max_fpm = fpm;
            }
        });
    }
    for (std::thread& worker : workers) worker.join();

    // Merge thread-private partial bins into one global result.
    output = Result();
    output.total_trips = static_cast<uint64_t>(n);
    for (const Result& local : partial) {
        output.hard_anomalies += local.hard_anomalies;
        output.max_fpm = std::max(output.max_fpm, local.max_fpm);
        for (int k = 0; k < NBINS; ++k) {
            Bin& destination = output.bins[static_cast<size_t>(k)];
            const Bin& source = local.bins[static_cast<size_t>(k)];
            destination.trips += source.trips;
            destination.sum_dist += source.sum_dist;
            destination.sum_fare += source.sum_fare;
            destination.sum_total += source.sum_total;
            destination.sum_tippct += source.sum_tippct;
            destination.sum_fpm += source.sum_fpm;
            destination.sum_fpm2 += source.sum_fpm2;
        }
    }

    // The statistical threshold is global per bin, so calculate it after merge.
    std::vector<double> thresholds;
    compute_thresholds(output, thresholds);

    // Second pass: each thread counts anomalies in a private counter array.
    std::vector<std::vector<uint64_t>> local_anomalies(
        static_cast<size_t>(thread_count), std::vector<uint64_t>(NBINS, 0));
    workers.clear();
    for (int t = 0; t < thread_count; ++t) {
        const size_t begin = n * static_cast<size_t>(t) / static_cast<size_t>(thread_count);
        const size_t end = n * static_cast<size_t>(t + 1) / static_cast<size_t>(thread_count);
        workers.emplace_back([&, t, begin, end]() {
            std::vector<uint64_t>& local = local_anomalies[static_cast<size_t>(t)];
            for (size_t i = begin; i < end; ++i) {
                const double fpm = static_cast<double>(fares[i]) /
                                   static_cast<double>(distances[i]);
                if (fpm > thresholds[bins[i]]) ++local[bins[i]];
            }
        });
    }
    for (std::thread& worker : workers) worker.join();

    for (int k = 0; k < NBINS; ++k) {
        uint64_t count = 0;
        for (int t = 0; t < thread_count; ++t) {
            count += local_anomalies[static_cast<size_t>(t)][static_cast<size_t>(k)];
        }
        output.bins[static_cast<size_t>(k)].anomalies = count;
    }
}

int main(int argc, char** argv) {
    if (argc < 2 || argc > 5) {
        fprintf(stderr,
                "usage: %s <clean.csv> [threads=4] [reps=3] [results.csv]\n",
                argv[0]);
        return 1;
    }

    const int threads = argc > 2 ? std::atoi(argv[2]) : 4;
    const int reps = argc > 3 ? std::atoi(argv[3]) : 3;
    if (threads < 1 || reps < 1) {
        fprintf(stderr, "threads and reps must both be positive integers\n");
        return 1;
    }

    Data data;
    const double load_start = now_sec();
    if (!load_csv(argv[1], data)) return 1;
    const double load_seconds = now_sec() - load_start;
    printf("THREAD_DATASET,%s,rows=%zu\n", argv[1], data.n);
    printf("THREAD_LOAD_SECONDS,%.6f\n", load_seconds);

    Result serial_reference;
    aggregate_serial_reference(data, serial_reference);

    Result result;
    aggregate_with_std_threads(data, result, threads);  // warm-up
    std::vector<double> timings;
    for (int rep = 1; rep <= reps; ++rep) {
        const double start = now_sec();
        aggregate_with_std_threads(data, result, threads);
        const double elapsed = now_sec() - start;
        timings.push_back(elapsed);
        printf("THREAD_TIME,%d,%d,%.6f\n", threads, rep, elapsed);
    }

    const double median_seconds = median(timings);
    printf("THREAD_MEDIAN,%d,%.6f\n", threads, median_seconds);
    if (!compare_results(result, serial_reference, "cpp_threads_vs_serial")) return 2;
    print_checksum(result);

    if (argc > 4) write_results(result, argv[4]);
    return 0;
}
