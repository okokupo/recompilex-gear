#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_DISPATCHEVIDENCE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_DISPATCHEVIDENCE_HPP

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <span>

namespace AgcDriver::DispatchEvidence {

inline bool Enabled() noexcept {
    static const bool enabled = !std::getenv("APS5_NO_HANG_DUMP") && !std::getenv("APS5_NO_SUBMIT_RING");
    return enabled;
}

struct Budget {
    const std::size_t limit;
    std::atomic<std::size_t> used{0};
};
inline Budget translated{12u << 20}, transformed{8u << 20}, guest{2u << 20}, constants{1u << 20};
inline constexpr std::size_t MaxShader = 2u << 20, MaxGuest = 128u << 10, MaxConstants = 128;
using Words = std::span<const std::uint32_t>;
struct Blob {
    Budget& budget;
    const std::size_t charge;
    const std::size_t count;
private:
    std::unique_ptr<std::uint32_t[]> storage;
public:
    Blob(Budget& owner, std::size_t cost, Words words, std::uint32_t generatorXor)
        : budget(owner), charge(cost), count(words.size()), storage(new std::uint32_t[count]) {
        std::memcpy(storage.get(), words.data(), words.size_bytes());
        if (count > 2) storage[2] ^= generatorXor;
    }
    ~Blob() {
        storage.reset();
        budget.used.fetch_sub(charge, std::memory_order_relaxed);
    }
    Words View() const { return {storage.get(), count}; }
};
using Copy = std::shared_ptr<const Blob>;
inline Copy Save(Budget& budget, Words words, std::size_t maxBytes, std::uint32_t generatorXor = 0) noexcept {
    if (words.empty() || words.size() > maxBytes / sizeof(std::uint32_t)) return {};
    const auto cost = words.size_bytes() + sizeof(Blob) + 64;
    auto before = budget.used.load(std::memory_order_relaxed);
    for (int attempt = 0; attempt < 4 && cost <= budget.limit - before; ++attempt) {
        if (!budget.used.compare_exchange_strong(before, before + cost, std::memory_order_relaxed)) continue;
        try { return std::make_shared<const Blob>(budget, cost, words, generatorXor); } catch (...) {
            budget.used.fetch_sub(cost, std::memory_order_relaxed);
            break;
        }
    }
    return {};
}

struct Pipeline {
    std::uint64_t generation = 0, high = 0, low = 0, hashHigh = 0, hashLow = 0;
    std::uint32_t generatorXor = 0, specCount = 0;
    bool changed = false;
    Copy module, spec;
};

inline std::atomic<std::uint64_t> nextGeneration{0};
template<class Info>
Pipeline Built(std::uint64_t high, std::uint64_t low, std::uint64_t hashHigh, std::uint64_t hashLow,
               Words changed, std::uint32_t generatorXor, const Info* info) noexcept {
    if (!Enabled()) return {};
    Pipeline p;
    p.generation = 1 + nextGeneration.fetch_add(1, std::memory_order_relaxed);
    p.high = high;
    p.low = low;
    p.hashHigh = hashHigh;
    p.hashLow = hashLow;
    p.generatorXor = generatorXor;
    p.changed = !changed.empty();
    if (p.changed) p.module = Save(transformed, changed, MaxShader, generatorXor);
    if (!info) return p;
    p.specCount = info->mapEntryCount;
    if (!p.specCount || p.specCount > MaxConstants) return p;
    std::array<std::uint32_t, 2 * MaxConstants> pairs;
    for (std::size_t i = 0; i < p.specCount; ++i) {
        const auto& entry = info->pMapEntries[i];
        if (entry.size != 4 || entry.offset > info->dataSize || info->dataSize - entry.offset < 4) return p;
        pairs[2 * i] = entry.constantID;
        std::memcpy(&pairs[2 * i + 1], static_cast<const std::byte*>(info->pData) + entry.offset, 4);
    }
    p.spec = Save(constants, {pairs.data(), 2u * p.specCount}, sizeof(pairs));
    return p;
}

struct Source {
    const void* shader;
    std::uint64_t address, key;
    Words code;
    const Source* previous;
    static inline thread_local const Source* current = nullptr;
    Source(const void* result, std::uint64_t program, std::uint64_t cacheKey, Words input)
        : shader(result), address(program), key(cacheKey), code(input), previous(current) { current = this; }
    ~Source() { current = previous; }
    Source(const Source&) = delete;
};

struct Binding {
    Pipeline pipeline;
    Copy code;
    std::uint64_t variant = 0, specialization = 0, key = 0, argument = 0, dispatch = 0, submission = 0;
    std::uint32_t ordinal = 0, parts = 1, multiplier = 1;
    bool split = false, listed = false;
    const char* status = "unavailable";
    const char* guestStatus = "unavailable";
};

struct Reuse {
    std::mutex mutex;
    std::uint64_t generation = 0;
    std::weak_ptr<const Blob> module, code;
};
inline std::array<Reuse, 64> recent;
inline Binding Bind(const Pipeline& pipeline, const void* shader, std::uint64_t address, std::uint64_t variant,
                    std::uint64_t specialization, std::uint64_t hashHigh, std::uint64_t hashLow, Words words) noexcept {
    Binding b;
    b.pipeline = pipeline;
    b.variant = variant;
    b.specialization = specialization;
    const auto* input = Source::current;
    if (input && (input->shader != shader || input->address != address)) input = nullptr;
    if (input) b.key = input->key;
    if (!pipeline.generation) return b;
    if (hashHigh != pipeline.hashHigh || hashLow != pipeline.hashLow) {
        b.status = "source-mismatch";
        return b;
    }
    try {
        auto& hint = recent[pipeline.generation % recent.size()];
        std::unique_lock lock(hint.mutex, std::try_to_lock);
        if (!lock) {
            b.status = b.pipeline.module ? "ok" : "busy";
            b.guestStatus = "busy";
            return b;
        }
        if (hint.generation == pipeline.generation) {
            if (!pipeline.changed) b.pipeline.module = hint.module.lock();
            if (input && !input->code.empty() && input->code.size() <= MaxGuest / 4) {
                auto saved = hint.code.lock();
                if (saved && saved->count == input->code.size() && !std::memcmp(saved->View().data(), input->code.data(), input->code.size_bytes())) b.code = saved;
            }
        }
        if (!pipeline.changed && !b.pipeline.module) b.pipeline.module = Save(translated, words, MaxShader, pipeline.generatorXor);
        if (input && !b.code) b.code = Save(guest, input->code, MaxGuest);
        hint.generation = pipeline.generation;
        hint.module = b.pipeline.module;
        hint.code = b.code;
        b.status = b.pipeline.module ? "ok" : (!pipeline.changed && words.empty() ? "empty" : "limit-or-allocation");
        if (input && !input->code.empty()) b.guestStatus = b.code ? "ok" : "limit-or-allocation";
    } catch (...) { b.status = "capture-error"; }
    return b;
}

}
#endif
