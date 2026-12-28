#pragma once
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iterator>
#include <thread>

namespace AgcDriver::R34Perf {
using Word = unsigned long long;

inline bool Enabled() noexcept {
    static const bool enabled = [] {
        const auto* v = std::getenv("APS5_R34_TIMING");
        return !v || std::strcmp(v, "0") != 0;
    }();
    return enabled;
}
inline bool Verbose() noexcept {
    static const bool verbose = [] {
        const auto* v = std::getenv("APS5_R34_IDLE_VERBOSE");
        return v && std::strcmp(v, "1") == 0;
    }();
    return verbose;
}
inline Word Now() noexcept {
    using namespace std::chrono;
    return static_cast<Word>(duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}
inline Word Tid() noexcept { return std::hash<std::thread::id>{}(std::this_thread::get_id()); }

enum Group : unsigned { DmaWrite, DmaCopy, ConstRam, Sample, Label, Deferred, Fill, UnknownStore, PacketDrain, Other, Count };
inline constexpr const char* names[] = {"dma-write","dma-copy","const-ram","sample-dump","label","deferred-label","cpu-fill","label-store","packet-drain","other"};
static_assert(std::size(names) == Count);

// Commit helpers may re-enter through completions. Keep the context on this thread only.
struct Store {
    inline static thread_local Store* active = nullptr;
    Store* previous = nullptr;
    Group group;
    Word bytes;
    bool aligned;
    int reason = -1;
    Word start = 0, locked = 0;
    void Locked() noexcept { if (Enabled()) locked = Now(); }
    Store(Group g, Word address, Word n) noexcept : group(g), bytes(n), aligned((address | n) % 4 == 0) {
        if (Enabled()) { start = Now(); previous = active; active = this; }
    }
    ~Store() { if (Enabled()) active = previous; }
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;
};
inline Group Classify(const char* s) noexcept {
    if (!s) return Other;
    if (std::strcmp(s, "label-store") == 0) {
        return Store::active && Store::active->group <= ConstRam ? Store::active->group : UnknownStore;
    }
    for (unsigned i = Sample; i < Other; ++i) if (std::strcmp(s, names[i]) == 0) return Group(i);
    return Other;
}

struct Bucket {
    Word total = 0, preN = 0, gpuLock = 0, prepare = 0;
    Word n = 0, peak = 0, slow = 0, bytes = 0, large = 0, unaligned = 0;
    Word r2 = 0, r3 = 0, r4 = 0;
    std::array<Word, 7> phases{};
};
struct Window {
    Word first = 0, calls = 0, nested = 0;
    std::array<Bucket, Count> groups{};
    void Print(Word end) noexcept {
        for (unsigned i = 0; i < Count; ++i) {
            const auto& b = groups[i];
            if (!b.n) continue;
            const auto& p = b.phases;
            std::fprintf(stderr, "[r34-idle] tid=%llu first_us=%llu end_us=%llu outer=%llu nested=%llu kind=%s n=%llu total_us=%llu pre_n=%llu gpu_lock_us=%llu prepare_us=%llu max_us=%llu ge16ms=%llu print_us=%llu store_us=%llu retire_us=%llu sync_us=%llu locks_us=%llu vk_us=%llu checks_us=%llu bytes=%llu over64k=%llu unaligned=%llu r2=%llu r3=%llu r4=%llu\n",
                         Tid(), first, end, calls, nested, names[i], b.n, b.total, b.preN, b.gpuLock, b.prepare, b.peak, b.slow, p[0], p[1], p[2], p[3], p[4], p[5], p[6],
                         b.bytes, b.large, b.unaligned, b.r2, b.r3, b.r4);
        }
        *this = {};
    }
};
inline thread_local Window window{};
inline thread_local unsigned depth = 0;
struct Drain {
    bool enabled = Enabled(), root = enabled && depth++ == 0;
    Group group;
    Word begin = 0, last = 0;
    std::array<Word, 7> elapsed{};
    bool complete = false, suppressed = false;
    // Only sample routine fallback noise. All resize/format, probes and exceptional sites stay raw.
    bool LogEntry(bool detailed) noexcept {
        if (detailed || group > UnknownStore || Verbose()) return true;
        static thread_local std::array<unsigned, Count> seen{};
        suppressed = (seen[group]++ % 256u) != 0;
        return !suppressed;
    }
    explicit Drain(const char* cause) noexcept : group(Classify(cause)) {
        if (root) begin = last = Now();
        else if (enabled) ++window.nested;
    }
    Drain(const Drain&) = delete;
    Drain& operator=(const Drain&) = delete;
    void Mark(unsigned i) noexcept {
        if (i == 6) complete = true;
        if (!root) return;
        const auto t = Now();
        elapsed[i] = t - last;
        last = t;
    }
    // Runs after queue locks have been released. No change to failure reporting.
    ~Drain() {
        if (suppressed && !complete)
            std::fprintf(stderr, "[gpu] wait-idle incomplete: kind=%s\n", names[group]);
        if (!enabled || --depth != 0 || !complete) return;
        auto& w = window;
        if (!w.calls) w.first = begin;
        auto& b = w.groups[group];
        ++b.n;
        const auto total = last - begin;
        b.total += total;
        if (total > b.peak) b.peak = total;
        b.slow += total >= 16000;
        for (unsigned i = 0; i < elapsed.size(); ++i) b.phases[i] += elapsed[i];
        // Pre-entry intervals are inclusive of any earlier drains (e.g. deferred labels).
        // Keep them separate from total_us, the sum of the seven WaitIdle phases.
        if (Store::active && Store::active->group == group && Store::active->locked) {
            const auto& s = *Store::active;
            ++b.preN;
            b.gpuLock += s.locked - s.start;
            b.prepare += begin - s.locked;
            b.bytes += s.bytes;
            b.large += s.bytes > 65536;
            b.unaligned += !s.aligned;
            b.r2 += s.reason == 2;
            b.r3 += s.reason == 3;
            b.r4 += s.reason == 4;
        }
        ++w.calls;
        if (last - w.first >= 5000000) w.Print(last);
    }
};

struct Build { Word program = 0, words = 0; const char* origin = "replay"; };
struct Pipeline {
    Build tag;
    bool enabled = Enabled();
    Word before = enabled ? Now() : 0, locked = 0, done = 0, rawUs = 0;
    int result = 0;
    void Locked() noexcept { if (enabled) locked = Now(); }
    void End(Word us, int status) noexcept {
        if (enabled) { done = Now(); rawUs = us; result = status; }
    }
    ~Pipeline() {
        if (!enabled || !done || done - before < 100000) return;
        std::fprintf(stderr, "[r34-pipe] tid=%llu start_us=%llu end_us=%llu origin=%s prog=0x%llx words=%llu lock_us=%llu call_us=%llu driver_us=%llu result=%d\n",
                     Tid(), before, done, tag.origin, tag.program, tag.words, locked-before, done-locked, rawUs, result);
    }
};
struct Presents {
    Word accepted = 0, last = 0, reported = 0;
    void Success(Word frame) noexcept {
        if (!Enabled()) return;
        const auto now = Now();
        ++accepted;
        if (reported && now - last < 5000000) return;
        std::fprintf(stderr, "[r34-present] mono_us=%llu frame=%llu accepted=%llu delta=%llu interval_us=%llu\n",
                     now, frame, accepted, reported ? accepted-reported : 0, reported ? now-last : 0);
        last = now;
        reported = accepted;
    }
};
}
