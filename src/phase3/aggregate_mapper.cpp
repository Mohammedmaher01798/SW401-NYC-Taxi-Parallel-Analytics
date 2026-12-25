#include "phase3_common.h"

#include <chrono>
#include <thread>

int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    using namespace phase3;

    const unsigned long long delay_every = env_unsigned("PHASE3_DELAY_EVERY", 0);
    const unsigned long long delay_ms = env_unsigned("PHASE3_DELAY_MS", 0);
    unsigned long long valid_rows = 0;

    std::string line;
    while (std::getline(std::cin, line)) {
        int bin = 0;
        float distance = 0.0f, fare = 0.0f, tip = 0.0f, total = 0.0f;
        if (!parse_taxi_row(line, bin, distance, fare, tip, total)) {
            continue;  // The header is expected; invalid rows are skipped.
        }

        const double dist = static_cast<double>(distance);
        const double fare_value = static_cast<double>(fare);
        const double fpm = fare_value / dist;

        Aggregate value;
        value.trips = 1;
        value.sum_distance = dist;
        value.sum_fare = fare_value;
        value.sum_total = static_cast<double>(total);
        value.sum_tip_pct = 100.0 * static_cast<double>(tip) / fare_value;
        value.sum_fare_per_mile = fpm;
        value.sum_fare_per_mile_squared = fpm * fpm;
        value.hard_anomalies = fpm > kHardFarePerMile ? 1 : 0;
        value.max_fare_per_mile = fpm;

        print_aggregate(bin_key(bin), value);
        ++valid_rows;

        // Optional delay is disabled during normal processing. It is used only
        // to keep the mapper active long enough for the worker-failure demo.
        if (delay_every > 0 && delay_ms > 0 && valid_rows % delay_every == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
        }
    }
    return 0;
}
