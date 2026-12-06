// mpi_analytics.cpp - Phase 2 (Member A): distributed-memory MPI version of the Phase 1 per-(pickup zone, hour)
// aggregation + fare-per-mile anomaly detection on NYC TLC Yellow Taxi data.
//
// Decomposition: 1-D block decomposition of the rows. Every trip is independent in pass 1 and only needs its
// bin's global threshold in pass 2, so each rank owns a contiguous block of rows and keeps a full private copy
// of the 6384 bins (~300 KB of partial sums). Only bins travel over the network, never rows (except in the
// --dist scatter mode, where rank 0 deliberately distributes the rows).
//
//   1. distribute  : --dist read    each rank reads its own byte range of the CSV (parallel I/O, file size via MPI_Bcast)
//                    --dist scatter rank 0 reads the file, MPI_Scatter sends each rank its row count and
//                                   MPI_Scatterv sends the rows (SoA columns)
//   2. pass 1      : local partial bins + local hard-anomaly count / max fare-per-mile
//   3. combine     : bins -> rank 0 with MPI_Reduce (--reduce coll) or a binomial tree of MPI_Send/MPI_Recv (--reduce p2p);
//                    global hard count and max fare-per-mile with MPI_Allreduce
//   4. thresholds  : rank 0 computes mean + 3*sd per bin, sends them to everyone (MPI_Bcast or p2p tree)
//   5. pass 2      : local z-score anomaly counts per bin
//   6. combine     : anomaly counts -> rank 0 (MPI_Reduce or p2p tree)
//   7. statistics  : per-rank row counts and timings collected with MPI_Gather
//
// Build : mpicxx -O3 -std=c++17 src/mpi_analytics.cpp -o bin/mpi_analytics
// Run   : mpirun -np 4 bin/mpi_analytics data/sample_100mb.csv [--dist read|scatter] [--reduce coll|p2p]
//                 [--reps 5] [--rows-per-rank N] [--threads T] [--verify] [--out results.csv]
// Hybrid bonus: build with -fopenmp, run "mpirun -np P ... --threads T" (P ranks x T OpenMP threads each)
#include <mpi.h>
#define SEQ_NO_MAIN
#include "sequential.cpp"     // aggregate_serial(): the Phase 1 reference used by --verify
#include "mpi_common.h"
#ifdef _OPENMP
#include <omp.h>
#endif

enum Dist { DIST_READ, DIST_SCATTER };
enum Reduce { RED_COLL, RED_P2P };

static int g_rank = 0, g_size = 1;

struct Timing { double total = 0, compute = 0, comm = 0; };

// ---- point-to-point building blocks (binomial trees, log2(p) rounds) ------------------------------------
// Tree reduction to rank 0 with MPI_Send/MPI_Recv: in round 'step' rank r (r % 2step == step) sends its partial
// sums to r - step and drops out; r (r % 2step == 0) receives and adds.
template <class T>
static void tree_reduce_sum(std::vector<T>& v, MPI_Datatype type, int tag) {
    std::vector<T> tmp(v.size());
    for (int step = 1; step < g_size; step <<= 1) {
        if (g_rank % (2 * step) == step) {
            MPI_Send(v.data(), (int)v.size(), type, g_rank - step, tag, MPI_COMM_WORLD);
            return;
        }
        if (g_rank % (2 * step) == 0 && g_rank + step < g_size) {
            MPI_Recv(tmp.data(), (int)tmp.size(), type, g_rank + step, tag, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
            for (size_t i = 0; i < v.size(); ++i) v[i] += tmp[i];
        }
    }
}

// Tree broadcast from rank 0 with MPI_Send/MPI_Recv (the reduction tree run backwards).
static void tree_bcast(std::vector<double>& v, int tag) {
    int top = 1; while (top < g_size) top <<= 1;
    for (int step = top / 2; step >= 1; step >>= 1) {
        if (g_rank % (2 * step) == 0 && g_rank + step < g_size)
            MPI_Send(v.data(), (int)v.size(), MPI_DOUBLE, g_rank + step, tag, MPI_COMM_WORLD);
        else if (g_rank % (2 * step) == step)
            MPI_Recv(v.data(), (int)v.size(), MPI_DOUBLE, g_rank - step, tag, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
    }
}

// ---- per-trip work (identical arithmetic to aggregate_serial) ---------------------------------------------
static inline void add_trip(Bin* bins, uint16_t bin, float distf, float faref, float tip, float total,
                            uint64_t& hard, double& maxf) {
    double dist = distf, fare = faref;
    double fpm = fare / dist;
    Bin& b = bins[bin];
    b.trips += 1;
    b.sum_dist += dist;
    b.sum_fare += fare;
    b.sum_total += total;
    b.sum_tippct += 100.0 * tip / fare;
    b.sum_fpm += fpm;
    b.sum_fpm2 += fpm * fpm;
    if (fpm > HARD_FPM) ++hard;
    if (fpm > maxf) maxf = fpm;
}

// ---- the distributed kernel (this is what is timed; data is already distributed) -------------------------
// On return, rank 0 holds the complete global Result. Arithmetic per trip is identical to aggregate_serial().
// T > 1 (hybrid bonus, --threads): each rank splits its own rows over T OpenMP threads with thread-private bins
// (the Phase 1 "local" strategy), merged in parallel over bins. Only the master thread calls MPI (FUNNELED).
static void mpi_kernel(const Data& d, Result& out, long long global_rows, Reduce red, int T, Timing* tm) {
    (void)T;                                           // unused in a build without -fopenmp
    double t0 = MPI_Wtime();
    Result loc;
    const size_t n = d.n;
    const uint16_t* B = d.bin.data();
    const float *D = d.dist.data(), *F = d.fare.data(), *TP = d.tip.data(), *TO = d.total.data();
    Bin* bins = loc.bins.data();
    uint64_t hard = 0; double maxf = 0;
#ifdef _OPENMP
    std::vector<std::vector<Bin>> tbins;
    if (T > 1) {                                       // pass 1 (local, OpenMP threads)
        tbins.resize(T);
        #pragma omp parallel num_threads(T) reduction(+:hard) reduction(max:maxf)
        {
            std::vector<Bin>& lb = tbins[omp_get_thread_num()];
            lb.assign(NBINS, Bin());                    // first touch by the owning thread
            Bin* p = lb.data();
            #pragma omp for schedule(static)
            for (long i = 0; i < (long)n; ++i) add_trip(p, B[i], D[i], F[i], TP[i], TO[i], hard, maxf);
        }
        #pragma omp parallel for num_threads(T) schedule(static)
        for (int k = 0; k < NBINS; ++k) {
            Bin& o = bins[k];
            for (int t = 0; t < T; ++t) {
                const Bin& s = tbins[t][k];
                o.trips += s.trips; o.sum_dist += s.sum_dist; o.sum_fare += s.sum_fare;
                o.sum_total += s.sum_total; o.sum_tippct += s.sum_tippct;
                o.sum_fpm += s.sum_fpm; o.sum_fpm2 += s.sum_fpm2;
            }
        }
    } else
#endif
    for (size_t i = 0; i < n; ++i) add_trip(bins, B[i], D[i], F[i], TP[i], TO[i], hard, maxf);   // pass 1 (local)
    double t1 = MPI_Wtime();

    // combine pass-1 bins on rank 0
    std::vector<double> dbl; std::vector<uint64_t> cnt;
    pack_bins(loc, dbl, cnt);
    if (red == RED_COLL) {
        std::vector<double> gd(g_rank == 0 ? dbl.size() : 0);
        std::vector<uint64_t> gc(g_rank == 0 ? cnt.size() : 0);
        MPI_Reduce(dbl.data(), g_rank == 0 ? gd.data() : nullptr, (int)dbl.size(), MPI_DOUBLE, MPI_SUM, 0, MPI_COMM_WORLD);
        MPI_Reduce(cnt.data(), g_rank == 0 ? gc.data() : nullptr, (int)cnt.size(), MPI_UINT64_T, MPI_SUM, 0, MPI_COMM_WORLD);
        if (g_rank == 0) { dbl.swap(gd); cnt.swap(gc); }
    } else {
        tree_reduce_sum(dbl, MPI_DOUBLE, 10);
        tree_reduce_sum(cnt, MPI_UINT64_T, 11);
    }
    // global scalars, needed by every rank's report -> Allreduce
    uint64_t ghard = 0; double gmax = 0;
    MPI_Allreduce(&hard, &ghard, 1, MPI_UINT64_T, MPI_SUM, MPI_COMM_WORLD);
    MPI_Allreduce(&maxf, &gmax, 1, MPI_DOUBLE, MPI_MAX, MPI_COMM_WORLD);

    // thresholds: computed once on rank 0 from the global bins, then sent to all ranks
    std::vector<double> thr(NBINS);
    if (g_rank == 0) {
        out = Result();
        unpack_bins(dbl, cnt, out);
        out.hard_anomalies = ghard; out.max_fpm = gmax; out.total_trips = (uint64_t)global_rows;
        compute_thresholds(out, thr);
    }
    if (red == RED_COLL) MPI_Bcast(thr.data(), NBINS, MPI_DOUBLE, 0, MPI_COMM_WORLD);
    else tree_bcast(thr, 12);
    double t2 = MPI_Wtime();

    std::vector<uint64_t> an(NBINS, 0);                // pass 2 (local)
    const double* TH = thr.data();
#ifdef _OPENMP
    if (T > 1) {
        std::vector<std::vector<uint64_t>> ta(T);
        #pragma omp parallel num_threads(T)
        {
            std::vector<uint64_t>& la = ta[omp_get_thread_num()];
            la.assign(NBINS, 0);
            #pragma omp for schedule(static)
            for (long i = 0; i < (long)n; ++i) {
                double fpm = (double)F[i] / (double)D[i];
                if (fpm > TH[B[i]]) la[B[i]] += 1;
            }
        }
        #pragma omp parallel for num_threads(T) schedule(static)
        for (int k = 0; k < NBINS; ++k)
            for (int t = 0; t < T; ++t) an[k] += ta[t][k];
    } else
#endif
    for (size_t i = 0; i < n; ++i) {
        double fpm = (double)F[i] / (double)D[i];
        if (fpm > TH[B[i]]) an[B[i]] += 1;
    }
    double t3 = MPI_Wtime();

    if (red == RED_COLL) {
        std::vector<uint64_t> ga(g_rank == 0 ? NBINS : 0);
        MPI_Reduce(an.data(), g_rank == 0 ? ga.data() : nullptr, NBINS, MPI_UINT64_T, MPI_SUM, 0, MPI_COMM_WORLD);
        if (g_rank == 0) an.swap(ga);
    } else {
        tree_reduce_sum(an, MPI_UINT64_T, 13);
    }
    if (g_rank == 0) for (int k = 0; k < NBINS; ++k) out.bins[k].anomalies = an[k];
    double t4 = MPI_Wtime();
    if (tm) { tm->total = t4 - t0; tm->compute = (t1 - t0) + (t3 - t2); tm->comm = (t2 - t1) + (t4 - t3); }
}

// ---- data distribution ------------------------------------------------------------------------------------
// Byte offset just past the first 'rows' data rows (header included). Rank 0 only; used for weak scaling.
static long long prefix_bytes(const char* path, long long rows) {
    FILE* f = fopen(path, "rb");
    if (!f) return -1;
    const size_t CH = 1 << 24;
    std::vector<char> buf(CH);
    long long lines_needed = rows + 1, off = 0;  // +1 for the header
    size_t r;
    while ((r = fread(buf.data(), 1, CH, f)) > 0) {
        const char* p = buf.data(); const char* e = p + r;
        while (p < e) {
            const char* nl = (const char*)memchr(p, '\n', e - p);
            if (!nl) break;
            p = nl + 1;
            if (--lines_needed == 0) { fclose(f); return off + (p - buf.data()); }
        }
        off += (long long)r;
    }
    fclose(f);
    return off;                                  // file has fewer rows: whole file
}

// --dist read: each rank reads the rows whose first byte falls in [size*r/p, size*(r+1)/p).
static bool distribute_read(const char* path, long long rows_limit, Data& d) {
    long long span = 0;
    if (g_rank == 0) span = rows_limit > 0 ? prefix_bytes(path, rows_limit) : file_size_bytes(path);
    MPI_Bcast(&span, 1, MPI_LONG_LONG, 0, MPI_COMM_WORLD);
    if (span < 0) return false;
    long long b = span * g_rank / g_size, e = span * (g_rank + 1) / g_size;
    return load_csv_range(path, b, e, d);
}

// --dist scatter: rank 0 reads everything, then MPI_Scatter (counts) + MPI_Scatterv (each column).
static bool distribute_scatter(const char* path, long long rows_limit, Data& d) {
    Data all;
    int ok = 1;
    std::vector<int> counts(g_size), displs(g_size);
    if (g_rank == 0) {
        ok = load_csv(path, all) ? 1 : 0;
        if (ok && rows_limit > 0 && (size_t)rows_limit < all.n) {
            all.n = (size_t)rows_limit;
            all.bin.resize(all.n); all.dist.resize(all.n); all.fare.resize(all.n);
            all.tip.resize(all.n); all.total.resize(all.n);
        }
        long long n = (long long)all.n;
        for (int r = 0, off = 0; r < g_size; ++r) {
            counts[r] = (int)(n / g_size + (r < n % g_size ? 1 : 0));
            displs[r] = off; off += counts[r];
        }
    }
    MPI_Bcast(&ok, 1, MPI_INT, 0, MPI_COMM_WORLD);
    if (!ok) return false;
    int mine = 0;
    MPI_Scatter(counts.data(), 1, MPI_INT, &mine, 1, MPI_INT, 0, MPI_COMM_WORLD);
    d = Data(); d.n = (size_t)mine;
    d.bin.resize(mine); d.dist.resize(mine); d.fare.resize(mine); d.tip.resize(mine); d.total.resize(mine);
    const bool root = g_rank == 0;
    MPI_Scatterv(root ? all.bin.data() : nullptr, counts.data(), displs.data(), MPI_UINT16_T,
                 d.bin.data(), mine, MPI_UINT16_T, 0, MPI_COMM_WORLD);
    MPI_Scatterv(root ? all.dist.data() : nullptr, counts.data(), displs.data(), MPI_FLOAT,
                 d.dist.data(), mine, MPI_FLOAT, 0, MPI_COMM_WORLD);
    MPI_Scatterv(root ? all.fare.data() : nullptr, counts.data(), displs.data(), MPI_FLOAT,
                 d.fare.data(), mine, MPI_FLOAT, 0, MPI_COMM_WORLD);
    MPI_Scatterv(root ? all.tip.data() : nullptr, counts.data(), displs.data(), MPI_FLOAT,
                 d.tip.data(), mine, MPI_FLOAT, 0, MPI_COMM_WORLD);
    MPI_Scatterv(root ? all.total.data() : nullptr, counts.data(), displs.data(), MPI_FLOAT,
                 d.total.data(), mine, MPI_FLOAT, 0, MPI_COMM_WORLD);
    return true;
}

static void usage(const char* p) {
    if (g_rank == 0)
        fprintf(stderr, "usage: mpirun -np P %s <clean.csv> [--dist read|scatter] [--reduce coll|p2p] [--reps N]\n"
                        "       [--rows-per-rank N] [--threads T] [--verify] [--out results.csv]\n", p);
}

int main(int argc, char** argv) {
    int provided = 0;
    MPI_Init_thread(&argc, &argv, MPI_THREAD_FUNNELED, &provided);   // only the master thread calls MPI
    MPI_Comm_rank(MPI_COMM_WORLD, &g_rank);
    MPI_Comm_size(MPI_COMM_WORLD, &g_size);
    if (argc < 2) { usage(argv[0]); MPI_Finalize(); return 1; }
    const char* path = argv[1];
    Dist dist = DIST_READ; Reduce red = RED_COLL;
    int reps = 5, threads = 1; long long rows_per_rank = 0; bool verify = false; const char* out_csv = nullptr;
    for (int i = 2; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> const char* { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--dist") dist = std::string(next()) == "scatter" ? DIST_SCATTER : DIST_READ;
        else if (a == "--reduce") red = std::string(next()) == "p2p" ? RED_P2P : RED_COLL;
        else if (a == "--reps") reps = atoi(next());
        else if (a == "--threads") threads = atoi(next());
        else if (a == "--rows-per-rank") rows_per_rank = atoll(next());
        else if (a == "--verify") verify = true;
        else if (a == "--out") out_csv = next();
        else { usage(argv[0]); MPI_Finalize(); return 1; }
    }
    if (reps < 1) reps = 1;
    if (threads < 1) threads = 1;
#ifndef _OPENMP
    if (threads > 1) {
        if (g_rank == 0) fprintf(stderr, "--threads needs an OpenMP build (-fopenmp)\n");
        MPI_Finalize(); return 1;
    }
#endif
    const long long rows_limit = rows_per_rank > 0 ? rows_per_rank * g_size : 0;

    // ---- 1. distribute ----
    Data d;
    MPI_Barrier(MPI_COMM_WORLD);
    double tl0 = MPI_Wtime();
    bool ok = dist == DIST_READ ? distribute_read(path, rows_limit, d) : distribute_scatter(path, rows_limit, d);
    double tload = MPI_Wtime() - tl0;
    int okall = 0, ok1 = ok ? 1 : 0;
    MPI_Allreduce(&ok1, &okall, 1, MPI_INT, MPI_MIN, MPI_COMM_WORLD);
    if (!okall) { if (g_rank == 0) fprintf(stderr, "data distribution failed\n"); MPI_Finalize(); return 1; }

    long long nloc = (long long)d.n, nglob = 0;
    MPI_Allreduce(&nloc, &nglob, 1, MPI_LONG_LONG, MPI_SUM, MPI_COMM_WORLD);
    double tload_max = 0;
    MPI_Reduce(&tload, &tload_max, 1, MPI_DOUBLE, MPI_MAX, 0, MPI_COMM_WORLD);
    std::vector<long long> rows_of(g_size);
    MPI_Gather(&nloc, 1, MPI_LONG_LONG, rows_of.data(), 1, MPI_LONG_LONG, 0, MPI_COMM_WORLD);
    if (g_rank == 0) {
        printf("CONFIG,file=%s,procs=%d,dist=%s,reduce=%s,rows=%lld,rows_per_rank_arg=%lld,threads=%d,thread_level=%d\n",
               path, g_size, dist == DIST_READ ? "read" : "scatter", red == RED_COLL ? "coll" : "p2p", nglob,
               rows_per_rank, threads, provided);
        printf("DISTRIBUTE_SECONDS,%.6f\n", tload_max);
        for (int r = 0; r < g_size; ++r) printf("RANK_ROWS,%d,%lld\n", r, rows_of[r]);
    }

    // ---- 2. timed kernel: 1 warm-up + reps, time = slowest rank, report median ----
    Result res;
    mpi_kernel(d, res, nglob, red, threads, nullptr);           // warm-up (Phase 1 protocol)
    std::vector<double> tt, tc, tm;
    Timing last;
    for (int k = 0; k < reps; ++k) {
        MPI_Barrier(MPI_COMM_WORLD);
        Timing t;
        mpi_kernel(d, res, nglob, red, threads, &t);
        double v[3] = {t.total, t.compute, t.comm}, mx[3] = {0, 0, 0};
        MPI_Reduce(v, mx, 3, MPI_DOUBLE, MPI_MAX, 0, MPI_COMM_WORLD);
        if (g_rank == 0) {
            tt.push_back(mx[0]); tc.push_back(mx[1]); tm.push_back(mx[2]);
            printf("MPI_TIME,%d,%d,%.6f,compute=%.6f,comm=%.6f\n", g_size, k + 1, mx[0], mx[1], mx[2]);
        }
        last = t;
    }
    // per-rank breakdown of the last repetition (load balance)
    double mine[3] = {last.total, last.compute, last.comm};
    std::vector<double> allt(3 * (size_t)g_size);
    MPI_Gather(mine, 3, MPI_DOUBLE, allt.data(), 3, MPI_DOUBLE, 0, MPI_COMM_WORLD);
    if (g_rank == 0) {
        for (int r = 0; r < g_size; ++r)
            printf("RANK_TIME,%d,%.6f,compute=%.6f,comm=%.6f\n", r, allt[3 * r], allt[3 * r + 1], allt[3 * r + 2]);
        printf("MPI_MEDIAN,%d,%.6f,compute=%.6f,comm=%.6f\n", g_size, median(tt), median(tc), median(tm));
        print_checksum(res);
        uint64_t s = 0; for (auto& b : res.bins) s += b.trips;
        printf("INVARIANT,sum_of_bin_trips==rows,%s\n", s == (uint64_t)nglob ? "PASS" : "FAIL");
        if (out_csv) write_results(res, out_csv);
    }

    // ---- 3. optional correctness check against the Phase 1 sequential kernel (rank 0 only) ----
    if (verify && g_rank == 0) {
        Data full;
        if (load_csv(path, full)) {
            if (rows_limit > 0 && (size_t)rows_limit < full.n) {
                full.n = (size_t)rows_limit;
                full.bin.resize(full.n); full.dist.resize(full.n); full.fare.resize(full.n);
                full.tip.resize(full.n); full.total.resize(full.n);
            }
            Result ref; aggregate_serial(full, ref);
            printf("SERIAL_");
            print_checksum(ref);
            compare_results(res, ref, "mpi_vs_serial");
        } else {
            printf("VERIFY,mpi_vs_serial,FAIL,cannot_load\n");
        }
    }
    MPI_Finalize();
    return 0;
}
