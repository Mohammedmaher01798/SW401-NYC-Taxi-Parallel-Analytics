#include "phase3_common.h"

#include <chrono>
#include <fstream>
#include <thread>

int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    using namespace phase3;

    const std::string threshold_path = argc >= 2 ? argv[1] : "thresholds.tsv";
    std::array<double, kBins> thresholds;
    thresholds.fill(kNoThreshold);

    std::ifstream threshold_file(threshold_path);
    if (!threshold_file) {
        std::cerr << "ERROR: cannot open threshold file: " << threshold_path << '\n';
        return 2;
    }

    std::string line;
    while (std::getline(threshold_file, line)) {
        std::string key, value;
        if (!split_key_value(line, key, value)) continue;
        int bin = 0;
        if (!parse_bin_key(key, bin)) continue;
        try {
            thresholds[bin] = std::stod(value);
        } catch (...) {
            std::cerr << "ERROR: invalid threshold for " << key << '\n';
            return 2;
        }
    }

    const unsigned long long delay_every = env_unsigned("PHASE3_DELAY_EVERY", 0);
    const unsigned long long delay_ms = env_unsigned("PHASE3_DELAY_MS", 0);
    unsigned long long valid_rows = 0;

    while (std::getline(std::cin, line)) {
        int bin = 0;
        float distance = 0.0f, fare = 0.0f, tip = 0.0f, total = 0.0f;
        if (!parse_taxi_row(line, bin, distance, fare, tip, total)) continue;

        const double fpm = static_cast<double>(fare) / static_cast<double>(distance);
        if (fpm > thresholds[bin]) {
            std::cout << bin_key(bin) << "\t1\n";
        }
        ++valid_rows;

        if (delay_every > 0 && delay_ms > 0 && valid_rows % delay_every == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
        }
    }
    return 0;
}
