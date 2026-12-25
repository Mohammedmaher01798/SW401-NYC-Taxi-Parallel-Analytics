#include "phase3_common.h"

#include <charconv>

int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    using namespace phase3;

    std::string line, current_key;
    std::uint64_t count = 0;
    bool have_current = false;

    auto flush = [&]() {
        if (have_current) std::cout << current_key << '\t' << count << '\n';
    };

    while (std::getline(std::cin, line)) {
        std::string key, payload;
        if (!split_key_value(line, key, payload)) continue;

        std::uint64_t value = 0;
        try {
            std::size_t used = 0;
            value = std::stoull(payload, &used);
            if (used != payload.size()) continue;
        } catch (...) {
            continue;
        }

        if (!have_current || key != current_key) {
            flush();
            current_key = key;
            count = value;
            have_current = true;
        } else {
            count += value;
        }
    }

    flush();
    return 0;
}
