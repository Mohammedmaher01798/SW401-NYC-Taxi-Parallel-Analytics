// mpi_common.h - Phase 2 helpers: byte-range CSV loading (each rank reads only its own slice of the file)
// and packing of the per-bin partial results into flat arrays that MPI can reduce.
//
// Re-uses the Phase 1 data model (Data, Bin, Result, parse_num, ...) from common.h unchanged.
#pragma once
#include "common.h"

// ---- file size (portable) -------------------------------------------------------------------------------
inline long long file_size_bytes(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return -1;
#ifdef _WIN32
    _fseeki64(f, 0, SEEK_END); long long s = _ftelli64(f);
#else
    fseeko(f, 0, SEEK_END); long long s = ftello(f);
#endif
    fclose(f);
    return s;
}

static inline void seek_abs(FILE* f, long long off) {
#ifdef _WIN32
    _fseeki64(f, off, SEEK_SET);
#else
    fseeko(f, (off_t)off, SEEK_SET);
#endif
}

// Parse one CSV line (8 numeric columns) starting at p and append it to d. Same parsing as load_csv().
static inline void append_row(const char* p, Data& d) {
    int zone = (int)parse_num(p); ++p;
    parse_num(p); ++p;                      // DOLocationID (unused)
    int hour = (int)parse_num(p); ++p;
    parse_num(p); ++p;                      // passenger_count (unused)
    float dist = (float)parse_num(p); ++p;
    float fare = (float)parse_num(p); ++p;
    float tip = (float)parse_num(p); ++p;
    float total = (float)parse_num(p);
    d.bin.push_back((uint16_t)(zone * NHOURS + hour));
    d.dist.push_back(dist); d.fare.push_back(fare); d.tip.push_back(tip); d.total.push_back(total);
}

// Load the rows whose first byte lies in [begin, end) of the file.
// Ownership rule: a line belongs to the slice that contains its first byte. Consecutive slices
// [0,b1), [b1,b2), ... therefore partition the rows exactly once, with no communication needed.
// The header line (the line starting at byte 0) is skipped.
inline bool load_csv_range(const char* path, long long begin, long long end, Data& d) {
    d = Data();
    FILE* f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "cannot open %s\n", path); return false; }
    long long fsz = file_size_bytes(path);
    if (end > fsz) end = fsz;
    if (begin >= end) { fclose(f); d.n = 0; return true; }

    // Find the first line that starts inside [begin, end): if byte begin-1 is '\n' the line starts at begin,
    // otherwise skip the partial line (it belongs to the previous slice).
    long long pos = begin;
    bool skip_first_line = true;          // at begin == 0 this skips the header
    if (begin > 0) {
        seek_abs(f, begin - 1);
        int c = fgetc(f);
        skip_first_line = (c != '\n');
    } else {
        seek_abs(f, 0);
    }

    size_t est = (size_t)((end - begin) / 36) + 1024;
    d.bin.reserve(est); d.dist.reserve(est); d.fare.reserve(est); d.tip.reserve(est); d.total.reserve(est);

    const size_t CH = 1 << 26;
    std::vector<char> buf(CH + 1);
    size_t have = 0;
    long long buf_off = pos;              // absolute file offset of buf[0]
    bool done = false;
    while (!done) {
        size_t r = fread(buf.data() + have, 1, CH - have, f);
        have += r;
        bool eof = (r == 0);
        size_t lim = have;
        if (!eof) { while (lim > 0 && buf[lim - 1] != '\n') --lim; }
        size_t p = 0;
        while (p < lim) {
            if (buf_off + (long long)p >= end) { done = true; break; }   // line starts in the next slice
            const char* s = buf.data() + p;
            const char* nl = (const char*)memchr(s, '\n', lim - p);
            if (!nl) {                                  // last line without trailing '\n' (eof only)
                if (!skip_first_line) { buf[have] = '\n'; append_row(s, d); }
                p = lim; break;
            }
            if (skip_first_line) skip_first_line = false;
            else append_row(s, d);
            p = (size_t)(nl - buf.data()) + 1;
        }
        if (eof || done) break;
        size_t left = have - p;
        memmove(buf.data(), buf.data() + p, left);
        buf_off += (long long)p;
        have = left;
    }
    fclose(f);
    d.n = d.bin.size();
    return true;
}

// ---- packing for MPI reductions ---------------------------------------------------------------------------
// The Bin struct is 64-byte aligned and mixes uint64/double, so we reduce two flat arrays instead of a
// derived datatype: NDBL doubles per bin (MPI_DOUBLE, MPI_SUM) and one trip count per bin (MPI_UINT64_T, MPI_SUM).
constexpr int NDBL = 6;   // sum_dist, sum_fare, sum_total, sum_tippct, sum_fpm, sum_fpm2

inline void pack_bins(const Result& r, std::vector<double>& dbl, std::vector<uint64_t>& cnt) {
    dbl.resize((size_t)NBINS * NDBL); cnt.resize(NBINS);
    for (int k = 0; k < NBINS; ++k) {
        const Bin& b = r.bins[k];
        double* o = &dbl[(size_t)k * NDBL];
        o[0] = b.sum_dist; o[1] = b.sum_fare; o[2] = b.sum_total;
        o[3] = b.sum_tippct; o[4] = b.sum_fpm; o[5] = b.sum_fpm2;
        cnt[k] = b.trips;
    }
}

inline void unpack_bins(const std::vector<double>& dbl, const std::vector<uint64_t>& cnt, Result& r) {
    for (int k = 0; k < NBINS; ++k) {
        Bin& b = r.bins[k];
        const double* o = &dbl[(size_t)k * NDBL];
        b.sum_dist = o[0]; b.sum_fare = o[1]; b.sum_total = o[2];
        b.sum_tippct = o[3]; b.sum_fpm = o[4]; b.sum_fpm2 = o[5];
        b.trips = cnt[k];
    }
}
