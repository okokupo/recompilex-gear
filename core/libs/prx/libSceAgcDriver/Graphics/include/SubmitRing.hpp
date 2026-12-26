#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_SUBMITRING_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_SUBMITRING_HPP

#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>

namespace AgcDriver::SubmitRing {

inline constexpr std::size_t Capacity = 64;
inline constexpr std::size_t SummaryBytes = 128;

enum class Tag : std::uint8_t {
    Recorder = 0,
    Present = 1,
    Resource = 2,
    SettleBatch = 3,
    SettleImport = 4,
    ClearImports = 5,
    MetalfxCompose = 6,
};

inline constexpr const char* Name(Tag tag) {
    switch (tag) {
        case Tag::Recorder: return "recorder";
        case Tag::Present: return "present";
        case Tag::Resource: return "resource";
        case Tag::SettleBatch: return "settle-batch";
        case Tag::SettleImport: return "settle-import";
        case Tag::ClearImports: return "clear-imports";
        case Tag::MetalfxCompose: return "metalfx-compose";
    }
    return "other";
}

inline constexpr bool Tracked(Tag tag) { return tag != Tag::MetalfxCompose; }

inline constexpr std::uint64_t ScopeShift = 40;
inline constexpr std::uint64_t ComposeId(std::uint64_t scope, std::uint64_t number) { return (scope << ScopeShift) | (number & ((std::uint64_t{1} << ScopeShift) - 1)); }

struct Entry {
    std::uint64_t seq = 0;
    std::uint64_t id = 0;
    std::int64_t atUs = 0;
    std::int32_t result = 0;
    Tag tag = Tag::Recorder;
    std::uint8_t done = 2;
    bool returned = false;
    char summary[SummaryBytes] = {};
};

using BeforePrint = void (*)() noexcept;

struct State {
    std::mutex mutex;
    Entry entries[Capacity];
    std::uint64_t next = 1;
    std::atomic<bool> printed{false};
    BeforePrint beforePrint = nullptr;
};

inline State& Get() {
    static State& state = *new State;
    return state;
}

inline bool Enabled() {
    static const bool enabled = std::getenv("APS5_NO_SUBMIT_RING") == nullptr;
    return enabled;
}

inline std::int64_t NowUs() noexcept {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

inline void SetBeforePrint(BeforePrint hook) noexcept { Get().beforePrint = hook; }

[[gnu::format(printf, 3, 4)]] inline std::uint64_t Record(Tag tag, std::uint64_t id, const char* format, ...) noexcept {
    if (!Enabled()) return 0;
    try {
        State& state = Get();
        std::lock_guard<std::mutex> lock(state.mutex);
        const std::uint64_t seq = state.next++;
        Entry& entry = state.entries[(seq - 1) % Capacity];
        entry.seq = seq;
        entry.id = id;
        entry.tag = tag;
        entry.atUs = NowUs();
        entry.result = 0;
        entry.returned = false;
        entry.done = Tracked(tag) ? 0 : 2;
        va_list arguments;
        va_start(arguments, format);
        std::vsnprintf(entry.summary, sizeof(entry.summary), format, arguments);
        va_end(arguments);
        return seq;
    } catch (...) {
        return 0;
    }
}

inline void NoteResult(std::uint64_t seq, std::int32_t result) noexcept {
    if (seq == 0) return;
    try {
        State& state = Get();
        std::lock_guard<std::mutex> lock(state.mutex);
        Entry& entry = state.entries[(seq - 1) % Capacity];
        if (entry.seq != seq) return;
        entry.result = result;
        entry.returned = true;
    } catch (...) {
    }
}

inline void MarkDone(std::uint64_t seq) noexcept {
    if (seq == 0) return;
    try {
        State& state = Get();
        std::lock_guard<std::mutex> lock(state.mutex);
        Entry& entry = state.entries[(seq - 1) % Capacity];
        if (entry.seq == seq && entry.done == 0) entry.done = 1;
    } catch (...) {
    }
}

inline void MarkDoneThrough(Tag tag, std::uint64_t throughId) noexcept {
    try {
        State& state = Get();
        std::lock_guard<std::mutex> lock(state.mutex);
        for (auto& entry : state.entries) {
            if (entry.seq == 0 || entry.tag != tag || entry.done != 0) continue;
            if ((entry.id >> ScopeShift) != (throughId >> ScopeShift)) continue;
            if (entry.id <= throughId) entry.done = 1;
        }
    } catch (...) {
    }
}

inline bool Print(const char* reason, std::FILE* out = stderr) noexcept {
    if (!Enabled() || out == nullptr) return false;
    State& state = Get();
    if (state.printed.exchange(true, std::memory_order_acq_rel)) return false;
    if (state.beforePrint != nullptr) state.beforePrint();
    try {
        const std::int64_t now = NowUs();
        std::lock_guard<std::mutex> lock(state.mutex);
        const std::uint64_t total = state.next - 1;
        const std::uint64_t kept = total < Capacity ? total : Capacity;
        char line[384];
        auto write = [&](int size) {
            if (size <= 0) return;
            std::fwrite(line, 1, static_cast<std::size_t>(size) < sizeof(line) ? static_cast<std::size_t>(size) : sizeof(line) - 1, out);
            std::fputc('\n', out);
        };
        write(std::snprintf(line, sizeof(line), "[gpu] submit-ring: %s; the last %llu of %llu vkQueueSubmit, newest first (done=1 completion was observed, 0 still pending, ? not tracked)",
                            reason != nullptr ? reason : "device lost", static_cast<unsigned long long>(kept), static_cast<unsigned long long>(total)));
        for (std::uint64_t count = 0; count < kept; ++count) {
            const std::uint64_t seq = total - count;
            const Entry& entry = state.entries[(seq - 1) % Capacity];
            if (entry.seq != seq) continue;
            const char done = entry.done == 1 ? '1' : entry.done == 0 ? '0' : '?';
            int size = std::snprintf(line, sizeof(line), "[gpu] submit-ring #%llu %s age=%lld done=%c %s", static_cast<unsigned long long>(seq), Name(entry.tag),
                                     static_cast<long long>(now - entry.atUs), done, entry.summary);
            if (size < 0) continue;
            if (entry.returned && entry.result != 0 && size < static_cast<int>(sizeof(line)) - 32) {
                size += std::snprintf(line + size, sizeof(line) - static_cast<std::size_t>(size), " vkQueueSubmit=%d", static_cast<int>(entry.result));
            }
            write(size);
        }
        return std::fflush(out) == 0;
    } catch (...) {
        return false;
    }
}

inline void ResetForTest() noexcept {
    State& state = Get();
    std::lock_guard<std::mutex> lock(state.mutex);
    for (auto& entry : state.entries) entry = Entry{};
    state.next = 1;
    state.printed.store(false);
}

inline std::uint64_t RecordedForTest() noexcept {
    State& state = Get();
    std::lock_guard<std::mutex> lock(state.mutex);
    return state.next - 1;
}

}

#endif
