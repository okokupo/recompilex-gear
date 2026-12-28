#pragma once
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>

namespace AgcDriver::Graphics::R36BatchPerf {
using Word = unsigned long long;
using Clock = std::chrono::steady_clock;
inline Word Us(Clock::time_point time) noexcept {
    return static_cast<Word>(std::chrono::duration_cast<std::chrono::microseconds>(time.time_since_epoch()).count());
}

// One timeline notification may retire multiple submissions. Only the interval
// after the previous observation can be charged again. This is NOT device time.
struct Bucket {
    Word groups = 0, us = 0;
    void Add(Word duration) noexcept { ++groups; us += duration; }
};
struct Program {
    Word program = 0, variant = 0, lastGroup = 0;
    Word dispatches = 0, soloDispatches = 0;
    Bucket present{}, solo{}, one{};
    Word soloMax = 0, soloClip = 0;
    bool AheadOf(const Program& other) const noexcept {
        if (solo.us != other.solo.us) return solo.us > other.solo.us;
        if (present.us != other.present.us) return present.us > other.present.us;
        return dispatches > other.dispatches;
    }
};
struct Totals {
    Word first = 0, end = 0, firstSerial = 0, lastSerial = 0;
    Word groups = 0, submits = 0, merged = 0, dispatches = 0, draws = 0;
    Word covered = 0, gap = 0, frontLatency = 0, clip = 0;
    Word submitLatency = 0, submitMax = 0;
    Word zero = 0, invalid = 0, discontinuities = 0, untracked = 0;
    Bucket solo{}, mixed{}, drawOnly{}, other{};
};
struct Report {
    Totals t;
    std::array<Program, 3> top{};
    void Print(Word tid) const noexcept {
        std::fprintf(stderr, "[r36-batch] tid=%llu first_us=%llu end_us=%llu serial=%llu:%llu groups=%llu submits=%llu merged=%llu disp=%llu draws=%llu covered_us=%llu gap_us=%llu front_us=%llu clip_us=%llu submit_sum_us=%llu submit_max_us=%llu zero=%llu invalid=%llu breaks=%llu untracked_disp=%llu solo=%llu:%llu mixed=%llu:%llu draw_only=%llu:%llu other=%llu:%llu\n",
            tid, t.first, t.end, t.firstSerial, t.lastSerial, t.groups, t.submits, t.merged, t.dispatches, t.draws,
            t.covered, t.gap, t.frontLatency, t.clip, t.submitLatency, t.submitMax, t.zero, t.invalid, t.discontinuities,
            t.untracked, t.solo.groups, t.solo.us, t.mixed.groups, t.mixed.us, t.drawOnly.groups, t.drawOnly.us, t.other.groups, t.other.us);
        for (const auto& p : top) {
            if (!p.dispatches) break;
            std::fprintf(stderr, "[r36-work] tid=%llu first_us=%llu end_us=%llu prog=0x%llx variant=%llx disp=%llu solo_disp=%llu solo=%llu:%llu solo_max_us=%llu solo_clip_us=%llu one=%llu:%llu mixed=%llu:%llu\n",
                tid, t.first, t.end, p.program, p.variant, p.dispatches, p.soloDispatches, p.solo.groups, p.solo.us,
                p.soloMax, p.soloClip, p.one.groups, p.one.us, p.present.groups - p.solo.groups, p.present.us - p.solo.us);
        }
    }
};

// Per GpuPace (one Recorder progress watcher), under its existing mutex.
// A full table loses only per-key detail; never evict a partial count.
class Window {
    static constexpr Word Interval = 5000000;
    Totals t{};
    std::array<Program, 128> keys{};
    std::size_t used = 0;
    Word previousSerial = 0;
    bool started = false;

    Program* Find(Word program, Word variant) noexcept {
        for (std::size_t i = 0; i < used; ++i)
            if (keys[i].program == program && keys[i].variant == variant) return &keys[i];
        if (used == keys.size()) return nullptr;
        auto& p = keys[used++];
        p = {};
        p.program = program;
        p.variant = variant;
        return &p;
    }
public:
    template<class Iterator>
    bool Observe(Iterator begin, Iterator end, Clock::time_point at) noexcept {
        if (begin == end) return false;
        const Word now = Us(at), front = Us(begin->submittedAt);
        if (!started) { t.end = std::min(front, now); started = true; }
        if (!t.groups) { t.first = t.end; t.firstSerial = begin->serial; }
        if (now < t.end) ++t.invalid;
        const Word stop = std::max(now, t.end);
        const Word start = std::clamp(front, t.end, stop);
        const Word duration = stop - start;
        const Word raw = now > front ? now - front : 0;
        const Word clipped = raw - duration;
        ++t.groups;
        if (!duration) ++t.zero;
        if (end - begin > 1) ++t.merged;
        t.frontLatency += raw;
        t.clip += clipped;
        t.covered += duration;
        t.gap += start - t.end;
        t.end = stop;

        Word program = 0, variant = 0, dispatches = 0, draws = 0;
        bool multiple = false;
        Program* first = nullptr;
        for (auto it = begin; it != end; ++it) {
            if (previousSerial && it->serial != previousSerial + 1) ++t.discontinuities;
            previousSerial = t.lastSerial = it->serial;
            ++t.submits;
            const Word submitted = Us(it->submittedAt);
            if (submitted > now || submitted < front) ++t.invalid;
            const Word latency = now > submitted ? now - submitted : 0;
            t.submitLatency += latency;
            t.submitMax = std::max(t.submitMax, latency);
            draws += it->draws;
            for (const auto& w : it->work) {
                auto* p = Find(w.program, w.variant);
                if (!dispatches) { program = w.program; variant = w.variant; first = p; }
                else if (program != w.program || variant != w.variant) multiple = true;
                ++dispatches;
                if (!p) { ++t.untracked; continue; }
                ++p->dispatches;
                if (p->lastGroup != t.groups) { p->present.Add(duration); p->lastGroup = t.groups; }
            }
        }
        t.draws += draws;
        t.dispatches += dispatches;
        if (!dispatches) (draws ? t.drawOnly : t.other).Add(duration);
        else if (multiple || draws) t.mixed.Add(duration);
        else {
            t.solo.Add(duration);
            if (first) {
                first->solo.Add(duration);
                if (end - begin == 1 && dispatches == 1) first->one.Add(duration);
                first->soloDispatches += dispatches;
                first->soloMax = std::max(first->soloMax, duration);
                first->soloClip += clipped;
            }
        }
        return t.end - t.first >= Interval;
    }

    Report Finish() noexcept {
        Report report{t};
        for (std::size_t i = 0; i < used; ++i) {
            auto candidate = keys[i];
            for (auto& p : report.top)
                if (candidate.AheadOf(p)) std::swap(candidate, p);
        }
        t = {};
        t.end = report.t.end; // retain overlap AND the next inter-observation gap
        used = 0;
        return report;
    }
};
}
