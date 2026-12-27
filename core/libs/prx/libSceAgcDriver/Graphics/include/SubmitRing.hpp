#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_SUBMITRING_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_SUBMITRING_HPP

#include "prx/libSceAgcDriver/Graphics/include/DispatchEvidence.hpp"
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <span>

namespace AgcDriver::SubmitRing {

inline constexpr std::size_t Capacity = 64;
inline constexpr std::size_t SummaryBytes = 320;
inline constexpr std::size_t DispatchSlots = 4;

enum class Tag : std::uint8_t {
    Recorder = 0,
    Present = 1,
    Resource = 2,
    SettleBatch = 3,
    SettleImport = 4,
    ClearImports = 5,
    MetalfxCompose = 6,
};

// How a completion was observed: a wait in Recorder::finish returned (Wait), a timeline or fence
// read found the batch done (Timeline), a fence wait or poll succeeded (Fence), vkQueueWaitIdle
// returned (QueueIdle), or a later batch of the same recorder completed (Through: observed for
// that batch, not for this one, so a lost device may have released it).
enum class How : std::uint8_t {
    None = 0,
    Wait = 'w',
    Timeline = 'r',
    Fence = 'f',
    QueueIdle = 'q',
    Through = 't',
};

inline constexpr char Name(How how) {
    switch (how) {
        case How::Wait: return 'w';
        case How::Timeline: return 'r';
        case How::Fence: return 'f';
        case How::QueueIdle: return 'q';
        case How::Through: return 't';
        case How::None: break;
    }
    return '-';
}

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

struct Dispatch {
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t z = 0;
    std::uint64_t program = 0;
    std::uintptr_t pipeline = 0;
    bool indirect = false;
    DispatchEvidence::Binding evidence{};
};

struct Entry {
    std::uint64_t seq = 0;
    std::uint64_t id = 0;
    std::int64_t atUs = 0;
    std::int32_t result = 0;
    Tag tag = Tag::Recorder;
    std::uint8_t done = 2;
    std::uint8_t waiting = 0;
    How how = How::None;
    std::int64_t doneAtUs = 0;
    bool returned = false;
    Dispatch dispatches[DispatchSlots];
    std::uint8_t dispatchCount = 0;
    std::uint32_t dispatchTotal = 0;
    char summary[SummaryBytes] = {};
};

using BeforePrint = void (*)() noexcept;

struct State {
    std::mutex mutex;
    Entry entries[Capacity];
    std::uint64_t next = 1;
    std::atomic<bool> printed{false};
    std::atomic<std::int64_t> lostAtUs{0};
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

inline void NoteLost() noexcept {
    auto& lost = Get().lostAtUs;
    std::int64_t expected = 0;
    lost.compare_exchange_strong(expected, NowUs());
}

inline void Attach(Entry& entry, std::span<const Dispatch> dispatches, std::uint32_t total) noexcept {
    entry.dispatchCount = 0;
    entry.dispatchTotal = total;
    for (auto& slot : entry.dispatches) {
        if (entry.dispatchCount < dispatches.size()) slot = dispatches[entry.dispatchCount++];
        else slot = {};
    }
}

inline std::uint64_t RecordImpl(Tag tag, std::uint64_t id, std::span<const Dispatch> dispatches, std::uint32_t total, const char* format, va_list arguments) noexcept {
    if (!Enabled()) return 0;
    try {
        State& state = Get();
        std::lock_guard<std::mutex> lock(state.mutex);
        if (state.lostAtUs.load(std::memory_order_acquire) != 0) return 0;
        const std::uint64_t seq = state.next++;
        Entry& entry = state.entries[(seq - 1) % Capacity];
        entry.seq = seq;
        entry.id = id;
        entry.tag = tag;
        entry.atUs = NowUs();
        entry.result = 0;
        entry.returned = false;
        entry.done = Tracked(tag) ? 0 : 2;
        entry.waiting = 0;
        entry.how = How::None;
        entry.doneAtUs = 0;
        Attach(entry, dispatches, total);
        std::vsnprintf(entry.summary, sizeof(entry.summary), format, arguments);
        return seq;
    } catch (...) {
        return 0;
    }
}

[[gnu::format(printf, 3, 4)]] inline std::uint64_t Record(Tag tag, std::uint64_t id, const char* format, ...) noexcept {
    va_list args;
    va_start(args, format);
    const auto seq = RecordImpl(tag, id, {}, 0, format, args);
    va_end(args);
    return seq;
}

[[gnu::format(printf, 4, 5)]] inline std::uint64_t RecordBatch(std::uint64_t id, std::span<const Dispatch> dispatches, std::uint32_t total, const char* format, ...) noexcept {
    va_list args;
    va_start(args, format);
    const auto seq = RecordImpl(Tag::Recorder, id, dispatches, total, format, args);
    va_end(args);
    return seq;
}

inline void NoteDispatches(std::uint64_t seq, std::span<const Dispatch> dispatches) noexcept {
    if (seq == 0) return;
    try {
        State& state = Get();
        std::lock_guard<std::mutex> lock(state.mutex);
        Entry& entry = state.entries[(seq - 1) % Capacity];
        if (entry.seq != seq) return;
        Attach(entry, dispatches, static_cast<std::uint32_t>(dispatches.size()));
    } catch (...) {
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

inline void SetWaiting(std::uint64_t seq, bool waiting) noexcept {
    if (seq == 0) return;
    try {
        State& state = Get();
        std::lock_guard<std::mutex> lock(state.mutex);
        Entry& entry = state.entries[(seq - 1) % Capacity];
        if (entry.seq != seq) return;
        entry.waiting = waiting ? 1 : 0;
    } catch (...) {
    }
}

inline void MarkDone(std::uint64_t seq, How how) noexcept {
    if (seq == 0) return;
    try {
        State& state = Get();
        std::lock_guard<std::mutex> lock(state.mutex);
        Entry& entry = state.entries[(seq - 1) % Capacity];
        if (entry.seq == seq && entry.done == 0) {
            entry.done = 1;
            entry.how = how;
            entry.doneAtUs = NowUs();
        }
        entry.waiting = 0;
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
            if (entry.id <= throughId) {
                entry.done = 1;
                entry.how = How::Through;
                entry.doneAtUs = NowUs();
            }
        }
    } catch (...) {
    }
}

// The guest program addresses of the dispatches recorded in the newest `withinUs` microseconds,
// newest first, each once; at most `max` of them.
inline std::size_t ProgramsForHang(std::int64_t withinUs, std::uint64_t* out, std::size_t max) noexcept {
    if (out == nullptr || max == 0) return 0;
    std::size_t count = 0;
    try {
        State& state = Get();
        const std::int64_t now = NowUs();
        std::lock_guard<std::mutex> lock(state.mutex);
        std::uint64_t ceiling = ~std::uint64_t{0};
        for (std::uint64_t round = 0; round < Capacity; ++round) {
            const Entry* newest = nullptr;
            for (const auto& entry : state.entries) {
                if (entry.seq == 0 || entry.seq >= ceiling) continue;
                if (newest == nullptr || entry.seq > newest->seq) newest = &entry;
            }
            if (newest == nullptr || count >= max) break;
            ceiling = newest->seq;
            if (newest->dispatchTotal == 0 || now - newest->atUs > withinUs) continue;
            for (std::size_t index = 0; index < newest->dispatchCount && count < max; ++index) {
                const std::uint64_t program = newest->dispatches[index].program;
                if (program == 0) continue;
                bool known = false;
                for (std::size_t existing = 0; existing < count; ++existing) known = known || out[existing] == program;
                if (!known) out[count++] = program;
            }
        }
        return count;
    } catch (...) {
        return count;
    }
}

struct Snapshot {
    std::array<Entry, Capacity> entries;
    std::uint64_t total = 0;
};

inline bool ReadSnapshot(Snapshot& out) {
    auto& state = Get();
    std::unique_lock lock(state.mutex, std::try_to_lock);
    if (!lock) return false;
    out.total = state.next - 1;
    for (std::size_t i = 0; i < Capacity; ++i) out.entries[i] = state.entries[i];
    return true;
}

inline bool Print(const char* reason, std::FILE* out = stderr) noexcept {
    if (!Enabled() || out == nullptr) return false;
    State& state = Get();
    if (state.printed.exchange(true, std::memory_order_acq_rel)) return false;
    if (state.beforePrint != nullptr) state.beforePrint();
    try {
        const std::int64_t now = NowUs();
        const std::int64_t lostAt = state.lostAtUs.load(std::memory_order_acquire);
        auto snapshot = std::make_unique<Snapshot>();
        if (!ReadSnapshot(*snapshot)) {
            std::fprintf(out, "[gpu] submit-ring unavailable: busy\n");
            return false;
        }
        const std::uint64_t total = snapshot->total;
        const std::uint64_t kept = total < Capacity ? total : Capacity;
        char line[768];
        auto write = [&](int size) {
            if (size <= 0) return;
            std::fwrite(line, 1, static_cast<std::size_t>(size) < sizeof(line) ? static_cast<std::size_t>(size) : sizeof(line) - 1, out);
            std::fputc('\n', out);
        };
        write(std::snprintf(line, sizeof(line), "[gpu] submit-ring: %s; the last %llu of %llu vkQueueSubmit, newest first (done=1 completion was observed, 0 still pending, ? not tracked; wait=1 a thread is inside the wait for it; doneAge=microseconds since its completion was observed, - never; how=w a wait returned, r a timeline or fence read, f a fence, q vkQueueWaitIdle, t flushed by a later batch of the same recorder, - none); sinceLost=%lld microseconds since the driver first saw VK_ERROR_DEVICE_LOST, -1 never",
                            reason != nullptr ? reason : "device lost", static_cast<unsigned long long>(kept), static_cast<unsigned long long>(total),
                            static_cast<long long>(lostAt == 0 ? -1 : now - lostAt)));
        for (std::uint64_t count = 0; count < kept; ++count) {
            const std::uint64_t seq = total - count;
            const Entry& entry = snapshot->entries[(seq - 1) % Capacity];
            if (entry.seq != seq) continue;
            const char done = entry.done == 1 ? '1' : entry.done == 0 ? '0' : '?';
            const std::int64_t age = now - entry.atUs;
            char doneAge[24] = "-";
            if (entry.done == 1 && entry.doneAtUs != 0) std::snprintf(doneAge, sizeof(doneAge), "%lld", static_cast<long long>(now - entry.doneAtUs));
            int size = std::snprintf(line, sizeof(line), "[gpu] submit-ring #%llu %s age=%lld done=%c wait=%u doneAge=%s how=%c %s", static_cast<unsigned long long>(seq), Name(entry.tag),
                                     static_cast<long long>(age), done, static_cast<unsigned>(entry.done == 0 ? entry.waiting : 0), doneAge, Name(entry.how), entry.summary);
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
    state.lostAtUs.store(0);
}

inline std::uint64_t RecordedForTest() noexcept {
    State& state = Get();
    std::lock_guard<std::mutex> lock(state.mutex);
    return state.next - 1;
}

}

#endif
