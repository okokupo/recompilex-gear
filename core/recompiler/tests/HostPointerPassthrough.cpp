#include "rx/Bridge.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <thread>
#include <utility>
#include <vector>

namespace {

int failures = 0;

void Check(bool condition, const char* what) {
    if (!condition) {
        ++failures;
        std::printf("FAIL %s\n", what);
    }
}

int Unregistered(int a, int b) {
    return a * 10 + b;
}

int Registered(int a, int b) {
    return a * 10 + b;
}

double UnregisteredFloat(double value) {
    return value * 2;
}

template <int Index>
int Numbered(int a, int b) {
    return a * 10 + b + Index;
}

using Fn = int (*)(int, int);

template <std::size_t... Index>
constexpr std::array<Fn, sizeof...(Index)> NumberedPointers(std::index_sequence<Index...>) {
    return {{&Numbered<static_cast<int>(Index)>...}};
}

constexpr std::array<Fn, 64> numbered = NumberedPointers(std::make_index_sequence<64>{});

std::atomic<int> threaded{0};

}

int main() {
#if defined(_WIN32)
    std::printf("rx_host_pointer_passthrough: skipped, IsHostCode has no Windows form\n");
    return 77;
#else
    const std::uint64_t unregistered = reinterpret_cast<std::uint64_t>(&Unregistered);
    const Fn first = rx::GuestCallable<Fn>(unregistered);
    Check(reinterpret_cast<std::uint64_t>(first) == unregistered, "an unregistered host function passes through GuestCallable unchanged");
    const Fn second = rx::GuestCallable<Fn>(unregistered);
    Check(reinterpret_cast<std::uint64_t>(second) == unregistered, "the second conversion of the same host function passes through unchanged");
    if (reinterpret_cast<std::uint64_t>(first) == unregistered) {
        Check(first(4, 2) == 42, "the unregistered host function is called directly and returns 42");
    }

    using FloatFn = double (*)(double);
    const std::uint64_t unregisteredFloat = reinterpret_cast<std::uint64_t>(&UnregisteredFloat);
    const FloatFn floating = rx::GuestCallable<FloatFn>(unregisteredFloat);
    Check(reinterpret_cast<std::uint64_t>(floating) == unregisteredFloat, "an unregistered host function with a floating-point signature passes through unchanged");
    if (reinterpret_cast<std::uint64_t>(floating) == unregisteredFloat) {
        Check(floating(21) == 42, "the floating-point host function is called directly and returns 42");
    }

    rx::RegisterBridge<&Registered>();
    const std::uint64_t registered = reinterpret_cast<std::uint64_t>(&Registered);
    const Fn bridged = rx::GuestCallable<Fn>(registered);
    Check(reinterpret_cast<std::uint64_t>(bridged) == registered && bridged(4, 2) == 42, "a registered host function passes through and is callable");

    std::vector<std::thread> workers;
    for (int index = 0; index < 8; ++index) {
        workers.emplace_back([] {
            bool ok = true;
            for (int round = 0; round < 200; ++round) {
                for (std::size_t number = 0; number < numbered.size(); ++number) {
                    const std::uint64_t address = reinterpret_cast<std::uint64_t>(numbered[number]);
                    const Fn pointer = rx::GuestCallable<Fn>(address);
                    if (reinterpret_cast<std::uint64_t>(pointer) != address || pointer(4, 2) != 42 + static_cast<int>(number)) ok = false;
                }
            }
            if (ok) ++threaded;
        });
    }
    for (auto& worker : workers) worker.join();
    Check(threaded == 8, "eight threads convert and call 64 distinct unregistered host functions at the same time");

    if (failures == 0) std::printf("rx_host_pointer_passthrough: all checks passed\n");
    return failures == 0 ? 0 : 1;
#endif
}
