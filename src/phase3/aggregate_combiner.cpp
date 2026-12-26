#include "phase3_common.h"

int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    using namespace phase3;

    std::string line, current_key;
    Aggregate current;
    bool have_current = false;

    auto flush = [&]() {
        if (have_current) print_aggregate(current_key, current);
    };

    while (std::getline(std::cin, line)) {
        std::string key, payload;
        if (!split_key_value(line, key, payload)) continue;

        Aggregate value;
        if (!parse_aggregate(payload, value)) continue;

        if (!have_current || key != current_key) {
            flush();
            current_key = key;
            current = value;
            have_current = true;
        } else {
            add(current, value);
        }
    }

    flush();
    return 0;
}
