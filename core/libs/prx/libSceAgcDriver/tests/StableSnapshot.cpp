#include "prx/libSceAgcDriver/Graphics/include/StableSnapshot.hpp"

#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <thread>

namespace {

void check(bool value, const char* message) {
    if (!value) {
        std::fprintf(stderr, "FAIL %s\n", message);
        std::exit(1);
    }
}

// Force a different generation between head and tail in every overlapping read.
// Atomic cells keep the test free of data races; the writer changes both sentinels
// outside the captured subrange. An unchanged capture alone must never suffice.
void contention(unsigned changes) {
    constexpr std::size_t size = 0x2a0;
    constexpr std::size_t offset = 0x28c;
    std::array<std::atomic<unsigned char>, size> guest{};
    std::array<std::byte, 8> captured{};
    for (std::size_t i = 0; i < captured.size(); ++i) {
        captured[i] = std::byte(i + 1);
        guest[offset + i] = static_cast<unsigned char>(i + 1);
    }
    std::atomic<unsigned> start{}, done{};
    std::thread writer([&] {
        for (unsigned generation = 1; generation <= changes; ++generation) {
            while (start.load() < generation) std::this_thread::yield();
            guest.front() = static_cast<unsigned char>(generation);
            guest.back() = static_cast<unsigned char>(generation);
            done = generation;
        }
    });
    unsigned calls = 0;
    std::byte* previous = nullptr;
    auto result = AgcDriver::Graphics::ReadStableSnapshot(size, offset, captured, [&](std::span<std::byte> out) {
        check(out.size() == size, "short copy");
        if (calls % 2 == 0) previous = out.data();
        else check(previous != out.data(), "aliased samples");
        ++calls;
        for (std::size_t i = 0; i < size; ++i) {
            if (i == size / 2 && calls <= changes) {
                start = calls;
                while (done.load() != calls) std::this_thread::yield();
            }
            out[i] = std::byte(guest[i].load());
        }
        if (calls <= changes) check(out.front() != out.back(), "expected torn input");
        return true;
    });
    if (changes == 6) check(result.bytes.empty() && result.retries == 2 && calls == 6, "torn pair escaped");
    else {
        check(result.bytes.size() == size && result.retries == 1 && calls == 4, "retry count");
        for (std::size_t i = 0; i < size; ++i) check(result.bytes[i] == std::byte(guest[i].load()), "mixed generations");
    }
    writer.join();
    std::printf("writer changes=%u reads=%u retries=%u accepted=%zu sentinels=PASS\n", changes, calls, result.retries, result.bytes.size());
}

}

int main() {
    using AgcDriver::Graphics::ReadStableSnapshot;
    const std::array capture{std::byte{3}, std::byte{4}};
    const auto copy = [](std::span<std::byte> out) {
        for (std::size_t i = 0; i < out.size(); ++i) out[i] = std::byte(i);
        return true;
    };
    check(ReadStableSnapshot(8, 3, capture, copy).bytes.size() == 8, "valid offset");
    check(ReadStableSnapshot(8, 2, capture, copy).bytes.empty(), "capture mismatch");
    check(ReadStableSnapshot(8, 7, capture, copy).bytes.empty(), "overrun");
    unsigned reads = 0;
    check(ReadStableSnapshot(8, 3, capture, [&](auto out) { return copy(out) && ++reads == 1; }).bytes.empty(), "short second read");
    contention(6);
    contention(2);
}
