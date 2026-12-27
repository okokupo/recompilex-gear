#pragma once

#include <algorithm>
#include <cstddef>
#include <span>
#include <utility>
#include <vector>

namespace AgcDriver::Graphics {

struct StableSnapshot {
    std::vector<std::byte> bytes;
    unsigned retries = 0;
    const char* comparison = "ineligible";
};

// L2 establishes repeatability, not atomicity: ABA and identical torn reads are possible.
// No pointer into the guest escapes. Each attempt gets two independent, complete reads.
template<class Copy>
StableSnapshot ReadStableSnapshot(std::size_t size, std::size_t offset, std::span<const std::byte> captured, Copy copy) {
    if (captured.empty() || offset > size || captured.size() > size - offset) return {};
    constexpr unsigned maxRetries = 2;
    for (unsigned retry = 0; ; ++retry) {
        std::vector<std::byte> first(size), second(size);
        if (!copy(std::span(first)) || !copy(std::span(second))) return {{}, retry, "unreadable"};
        if (first != second) {
            if (retry == maxRetries) return {{}, retry, "unstable"};
            continue;
        }
        if (!std::equal(captured.begin(), captured.end(), first.data() + offset)) return {{}, retry, "different"};
        return {std::move(first), retry, "equal"};
    }
}

}
