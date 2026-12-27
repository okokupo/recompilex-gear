#pragma once

#include "prx/libc/include/general/LogMacros.hpp"
#include <atomic>
#include <chrono>
#include <functional>
#include <thread>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>

namespace AgcDriver::Graphics::SnapshotDiagnostic {

inline bool Enabled() {
    static const bool enabled = [] {
        const auto* value = std::getenv("APS5_SNAPSHOT_DIAG");
        return !value || std::strcmp(value, "0") != 0;
    }();
    return enabled;
}

using Word = unsigned long long;
inline Word MonotonicUs() noexcept {
    return static_cast<Word>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

inline Word ThreadTag() noexcept {
    return static_cast<Word>(std::hash<std::thread::id>{}(std::this_thread::get_id()));
}

struct Origin {
    Word submission, offset, pc, high, low;
    unsigned queue, opcode;
    bool indirect;
};

enum class Event { Budget, Pipeline, Mesh, Submit, Done, Wait, Slow, Present, Pixels, StableAccept, StableReject, Scene, Survey, Count };

inline constexpr char MeshFormat[] = "mesh recorder=%llu serial=%llu indirect=%d subdraw=%u";
inline constexpr char SubmitFormat[] = "submit recorder=%llu serial=%llu result=%d";
inline constexpr char CompleteFormat[] = "complete recorder=%llu serial=%llu wait=%d";
inline constexpr char BudgetFormat[] = "budget limit=%llu before=%llu after=%llu trimmed=%d";
inline constexpr char PipelineFormat[] = "pipeline mesh=1 result=%d";
inline constexpr char FrameFormat[] = "frame=%llu image=%u src=%llx width=%u height=%u resident=%d uniform=%d clear=%d clearRGBA=0,0,0,%d recorderSerial=%llu";
inline constexpr char PresentFormat[] = "present frame=%llu image=%u result=%d";
inline constexpr char WaitFormat[] = "wait queue=%x addr=%llx function=%u ref=%llx mask=%llx sampled=%d lastMemory=%llx reason=%s ms=%llu";

template<class... Args>
void Note(Event event, const char* format, Args... args) noexcept {
    if (!Enabled()) return;
    static_assert(sizeof...(args) != 0);
    static std::atomic<unsigned> counts[static_cast<unsigned>(Event::Count)]{};
    auto& count = counts[static_cast<unsigned>(event)];
    if (count.load(std::memory_order_relaxed) >= 64 || count.fetch_add(1, std::memory_order_relaxed) >= 64) return;
    try {
        char text[512]{};
        std::snprintf(text, sizeof(text), format, args...);
        WriteLogLine(stderr, "[snapshot] %s mono_us=%llu tid=%llu\n", text, MonotonicUs(), ThreadTag());
    } catch (...) {
        // Diagnostics cannot change the result of a wait or a submission.
    }
}

}
