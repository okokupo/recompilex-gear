#pragma once
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

namespace AgcDriver::R36QueuePerf {
using Clock = std::chrono::steady_clock;
using Word = unsigned long long;
inline Word Ns(Clock::time_point at) noexcept {
    return static_cast<Word>(std::chrono::duration_cast<std::chrono::nanoseconds>(at.time_since_epoch()).count());
}
struct Report {
    Word epoch = 0, first = 0, end = 0, after = 0, through = 0;
    Word expected = 0, found = 0, missing = 0, breaks = 0, invalid = 0;
    Word calls = 0, total = 0, peak = 0, overlap = 0, zero = 0;
    Word unstamped = 0, badStamp = 0, stamped = 0;
    bool Complete() const noexcept {
        return end > first && calls && !breaks && !invalid && !missing && !overlap && expected == calls &&
               through >= after && through - after == expected && total <= end - first;
    }
    void Print() const noexcept {
        if (!epoch) return;
        std::fprintf(stderr, "[r36-queue] epoch=%llu first_ns=%llu end_ns=%llu serial_oc=%llu:%llu expected=%llu found=%llu missing=%llu breaks=%llu invalid=%llu calls=%llu sum_ns=%llu max_ns=%llu overlap_ns=%llu zero=%llu unstamped=%llu bad_stamp=%llu stamped=%llu complete=%d\n",
                     epoch, first, end, after, through, expected, found, missing, breaks, invalid, calls, total, peak, overlap, zero, unstamped, badStamp, stamped, int(Complete()));
    }
};
struct Deferred {
    Report value;
    ~Deferred() { value.Print(); }
};
// Only the serial-ordered copies returned by CompletedBatches. No new ring access.
// Windows start at the first call or the previous closed window's last return.
struct Window {
    Report t;
    Word nextEpoch = 1;
    template<class Entries>
    void Observe(Word after, Word through, Word missing, const Entries& entries, Report& out) noexcept {
        if (!t.epoch) {
            t.epoch = nextEpoch++;
            t.after = t.through = after;
        }
        if (after != t.through || through < after) ++t.breaks;
        t.through = through;
        const Word count = through >= after ? through - after : 0;
        t.expected += count;
        if (entries.size() + missing != count) ++t.breaks;
        t.missing += missing;
        Word previous = after;
        for (const auto& b : entries) {
            ++t.found;
            if (b.serial <= previous || b.serial > through) ++t.breaks;
            previous = b.serial;
            if (!b.gpuStartNs && !b.gpuEndNs) ++t.unstamped;
            else if (b.gpuStartNs > 0 && b.gpuEndNs > b.gpuStartNs && std::isfinite(b.gpuEndNs)) ++t.stamped;
            else ++t.badStamp;
            if (b.queueEnter <= Clock::time_point{} || b.queueLeave < b.queueEnter) {
                ++t.invalid;
                continue;
            }
            const Word start = Ns(b.queueEnter), end = Ns(b.queueLeave);
            if (!t.first) t.first = t.end = start;
            if (start < t.end) {
                t.overlap += std::min(t.end, end) - start;
                ++t.breaks; // Never infer a fraction from overlapping or reordered calls.
            }
            ++t.calls;
            if (end == start) ++t.zero;
            t.total += end - start;
            t.peak = std::max(t.peak, end - start);
            t.end = std::max(t.end, end);
        }
        // At most one report per unlocked retirement pass. Extend the next window on catch-up.
        if (out.epoch || t.end - t.first < 10000000000ULL) return;
        out = t;
        t = {};
        t.epoch = nextEpoch++;
        t.first = t.end = out.end;
        t.after = t.through = through;
    }
};
}
