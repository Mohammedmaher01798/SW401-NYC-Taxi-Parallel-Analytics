#pragma once

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>

namespace phase3 {

constexpr int kZones = 266;          // Zone IDs 1..265; index 0 unused.
constexpr int kHours = 24;
constexpr int kBins = kZones * kHours;
constexpr double kHardFarePerMile = 100.0;
constexpr double kZThreshold = 3.0;
constexpr std::uint64_t kMinTripsForZScore = 30;
constexpr double kNoThreshold = 1.0e300;

struct Aggregate {
    std::uint64_t trips = 0;
    double sum_distance = 0.0;
    double sum_fare = 0.0;
    double sum_total = 0.0;
    double sum_tip_pct = 0.0;
    double sum_fare_per_mile = 0.0;
    double sum_fare_per_mile_squared = 0.0;
    std::uint64_t hard_anomalies = 0;
    double max_fare_per_mile = 0.0;
};

inline std::string bin_key(int bin) {
    std::ostringstream out;
    out << 'B' << std::setw(5) << std::setfill('0') << bin;
    return out.str();
}

inline bool parse_bin_key(const std::string& key, int& bin) {
    if (key.size() != 6 || key[0] != 'B') return false;
    char* end = nullptr;
    errno = 0;
    const long value = std::strtol(key.c_str() + 1, &end, 10);
    if (errno != 0 || end == key.c_str() + 1 || *end != '\0' || value < 0 || value >= kBins) {
        return false;
    }
    bin = static_cast<int>(value);
    return true;
}

// The Phase 1 CSV contains eight unquoted numeric fields:
// PULocationID,DOLocationID,pickup_hour,passenger_count,
// trip_distance,fare_amount,tip_amount,total_amount
// The original loader stores the measured columns as float before converting
// them to double for accumulation. We preserve that behavior here.
inline bool parse_taxi_row(const std::string& line, int& bin,
                           float& distance, float& fare,
                           float& tip, float& total) {
    const char* p = line.c_str();
    float fields[8]{};

    for (int i = 0; i < 8; ++i) {
        char* end = nullptr;
        errno = 0;
        fields[i] = std::strtof(p, &end);
        if (end == p || errno == ERANGE) return false;  // Also skips the CSV header.
        if (i < 7) {
            if (*end != ',') return false;
            p = end + 1;
        } else {
            // Only whitespace or a CR may follow the final numeric field.
            while (*end == ' ' || *end == '\t' || *end == '\r') ++end;
            if (*end != '\0') return false;
        }
    }

    const int zone = static_cast<int>(fields[0]);
    const int hour = static_cast<int>(fields[2]);
    distance = fields[4];
    fare = fields[5];
    tip = fields[6];
    total = fields[7];

    if (zone < 1 || zone > 265 || hour < 0 || hour >= kHours ||
        !(distance > 0.0f) || !(fare > 0.0f)) {
        return false;
    }

    bin = zone * kHours + hour;
    return true;
}

inline void add(Aggregate& target, const Aggregate& value) {
    target.trips += value.trips;
    target.sum_distance += value.sum_distance;
    target.sum_fare += value.sum_fare;
    target.sum_total += value.sum_total;
    target.sum_tip_pct += value.sum_tip_pct;
    target.sum_fare_per_mile += value.sum_fare_per_mile;
    target.sum_fare_per_mile_squared += value.sum_fare_per_mile_squared;
    target.hard_anomalies += value.hard_anomalies;
    if (value.max_fare_per_mile > target.max_fare_per_mile) {
        target.max_fare_per_mile = value.max_fare_per_mile;
    }
}

// Mapper/combiner payload: 9 comma-separated values, in this exact order:
// trips,sum_distance,sum_fare,sum_total,sum_tip_pct,sum_fpm,sum_fpm2,hard_count,max_fpm
inline bool parse_aggregate(const std::string& payload, Aggregate& value) {
    std::istringstream in(payload);
    std::string fields[9];
    for (int i = 0; i < 9; ++i) {
        if (!std::getline(in, fields[i], ',')) return false;
    }
    std::string extra;
    if (std::getline(in, extra, ',')) return false;

    try {
        std::size_t used = 0;
        value.trips = std::stoull(fields[0], &used);
        if (used != fields[0].size()) return false;
        value.sum_distance = std::stod(fields[1]);
        value.sum_fare = std::stod(fields[2]);
        value.sum_total = std::stod(fields[3]);
        value.sum_tip_pct = std::stod(fields[4]);
        value.sum_fare_per_mile = std::stod(fields[5]);
        value.sum_fare_per_mile_squared = std::stod(fields[6]);
        value.hard_anomalies = std::stoull(fields[7], &used);
        if (used != fields[7].size()) return false;
        value.max_fare_per_mile = std::stod(fields[8]);
    } catch (...) {
        return false;
    }
    return true;
}

inline void print_aggregate(const std::string& key, const Aggregate& value) {
    std::cout << key << '\t'
              << value.trips << ','
              << std::setprecision(17) << value.sum_distance << ','
              << value.sum_fare << ','
              << value.sum_total << ','
              << value.sum_tip_pct << ','
              << value.sum_fare_per_mile << ','
              << value.sum_fare_per_mile_squared << ','
              << value.hard_anomalies << ','
              << value.max_fare_per_mile << '\n';
}

inline bool split_key_value(const std::string& line,
                            std::string& key, std::string& value) {
    const std::size_t tab = line.find('\t');
    if (tab == std::string::npos || tab == 0) return false;
    key = line.substr(0, tab);
    value = line.substr(tab + 1);
    return true;
}

inline double threshold_for(const Aggregate& value) {
    if (value.trips < kMinTripsForZScore) return kNoThreshold;
    const double mean = value.sum_fare_per_mile / static_cast<double>(value.trips);
    const double variance = std::max(
        0.0,
        value.sum_fare_per_mile_squared / static_cast<double>(value.trips) - mean * mean);
    return mean + kZThreshold * std::sqrt(variance);
}

inline unsigned long long env_unsigned(const char* name, unsigned long long fallback = 0) {
    const char* raw = std::getenv(name);
    if (!raw || !*raw) return fallback;
    char* end = nullptr;
    errno = 0;
    const unsigned long long value = std::strtoull(raw, &end, 10);
    if (errno != 0 || end == raw || *end != '\0') return fallback;
    return value;
}

}  // namespace phase3
