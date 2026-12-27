#pragma once

#include "prx/libSceAgcDriver/Execution/include/ComputePipelineCapture.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include <array>
#include <atomic>
#include <type_traits>
#include <chrono>
#include <cstdio>
#include <exception>
#include <fstream>
#include <mutex>
#include <string_view>
#include <utility>

namespace AgcDriver::PipelineFailure {

using Word = unsigned long long;
struct Source {
    Word dispatch = 0, submission = 0, program = 0;
    unsigned queue = 0;
};
inline thread_local Source current{};
inline std::atomic<Word> nextDispatch{0};
struct Origin {
    Source previous;
    explicit Origin(Source source) : previous(std::exchange(current, source)) {}
    ~Origin() { current = previous; }
};

inline std::atomic<unsigned> active{0}, queued{0};
struct Waiting {
    std::atomic<bool> counted{true};
    Waiting() { ++queued; }
    void Start() { if (counted.exchange(false)) --queued; }
    ~Waiting() { Start(); }
};
struct Counts {
    int result = 0;
    unsigned running = 0, waiting = 0;
    Word micros = 0;
    int raw = 0;
    bool module = false;
};
inline thread_local Counts last{};

struct BuildTrace;
inline thread_local BuildTrace* building = nullptr;
struct BuildTrace {
    BuildTrace* previous = std::exchange(building, this);
    int exceptions = std::uncaught_exceptions();
    unsigned attempts = 0, modules = 0, pipelines = 0;
    bool rejected = false;
    int result = 0;
    BuildTrace() = default;
    BuildTrace(const BuildTrace&) = delete;
    BuildTrace& operator=(const BuildTrace&) = delete;
    ~BuildTrace() {
        building = previous;
        if (!rejected) return;
        std::fprintf(stderr, "[pipeline] final=%s attempts=%u moduleCalls=%u pipelineCalls=%u lastVkResult=%d dispatch=%llu submission=%llu queue=%x\n",
            std::uncaught_exceptions() > exceptions ? "failed" : "success", attempts, modules, pipelines, result, current.dispatch, current.submission, current.queue);
        std::fflush(stderr);
    }
};

inline void EffectiveResult(VkResult result) noexcept {
    last.result = int(result);
    if (building) {
        building->result = last.result;
        if (result != VK_SUCCESS) building->rejected = true;
    }
}

template<class Function> auto Counted(Function fn) {
    return [fn](auto... args) {
        const auto start = std::chrono::steady_clock::now();
        ++active;
        struct Leave { ~Leave() { --active; } } leave;
        const auto result = fn(args...);
        constexpr bool module = std::is_same_v<Function, PFN_vkCreateShaderModule>;
        if (building) {
            if (module) ++building->modules;
            else ++building->pipelines;
        }
        const auto elapsed = std::chrono::steady_clock::now() - start;
        last = {int(result), active.load(), queued.load(), static_cast<Word>(std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count()), int(result), module};
        EffectiveResult(result);
        return result;
    };
}

inline bool RefusedModule(std::string_view text) noexcept {
    return last.module && last.result == VK_ERROR_INITIALIZATION_FAILED && text.ends_with("vkCreateShaderModule: Vulkan result -3");
}

inline bool Creation(std::string_view text) noexcept {
    return text.find(": Vulkan result ") != text.npos && (text.find("vkCreateComputePipelines") != text.npos ||
        text.find("vkCreateGraphicsPipelines") != text.npos || text.find("vkCreateShaderModule") != text.npos);
}

#ifdef RX_IOS_PIPELINE_HOST
std::filesystem::path Documents();
void ReturnToHost() noexcept;
#else
inline std::filesystem::path Documents() { return {}; }
inline void ReturnToHost() noexcept {}
#endif

inline bool Controlled(const std::exception_ptr& error) noexcept {
#ifdef RX_IOS_PIPELINE_HOST
    try {
        if (error) std::rethrow_exception(error);
    } catch (const std::runtime_error& cause) {
        const std::string_view text = cause.what();
        if (!Creation(text)) return false;
        const auto at = text.find(": Vulkan result -3");
        if (at == text.npos) return false;
        const auto end = at + std::string_view(": Vulkan result -3").size();
        return end == text.size() || text[end] < '0' || text[end] > '9';
    } catch (...) {}
#else
    (void)error;
#endif
    return false;
}

inline std::exception_ptr Cancellation(const std::exception_ptr& error) {
    return Controlled(error) ? std::make_exception_ptr(ProcessShutdown{}) : error;
}

inline Word Fingerprint(std::span<const std::uint32_t> words) {
    Word hash = 0xcbf29ce484222325ull;
    for (auto b : std::as_bytes(words)) hash = (hash ^ static_cast<unsigned char>(b)) * 0x100000001b3ull;
    return hash;
}

struct Module {
    const char* kind;
    unsigned stage;
    Word high, low, program;
    std::span<const std::uint32_t> words;
    const char* origin;
    unsigned generatorXor = 0;
};

inline std::array<std::uint32_t, 3> LiteralGroupSize(std::span<const std::uint32_t> words) {
    for (std::size_t at = 5; at < words.size();) {
        const auto count = words[at] >> 16u;
        if (!count || count > words.size() - at) break;
        if (count == 6 && (words[at] & 0xffffu) == 16 && words[at + 2] == 17) return {words[at + 3], words[at + 4], words[at + 5]};
        at += count;
    }
    return {};
}

struct Archive {
    static constexpr std::size_t FileLimit = 36u << 20;
    static constexpr std::size_t TotalLimit = 64u << 20;
    std::filesystem::path root;
    std::size_t bytes = 0;
    void Save(const std::string& name, std::span<const std::byte> data) {
        if (data.empty() || data.size() > FileLimit || data.size() > TotalLimit - bytes) throw std::runtime_error("capture limit");
        std::ofstream file(root / name, std::ios::binary);
        file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        file.close();
        if (!file) throw std::runtime_error("capture write");
        bytes += data.size();
    }
};

inline std::atomic<unsigned> reports{0};
inline std::atomic<bool> foregroundSaved{false}, backgroundSaved{false};

template<class Save> void Record(Module module, bool background, Save save) noexcept {
    const auto counts = last;
    auto& saved = background ? backgroundSaved : foregroundSaved;
    const bool first = !saved.exchange(true);
    if (!first && reports.fetch_add(1) >= 14) return;
    const auto attempt = building ? building->attempts : 1u;
    const auto group = LiteralGroupSize(module.words);
    char metadata[768]{};
    std::snprintf(metadata, sizeof(metadata), "kind=%s stage=%u module=%016llx%016llx words=%zu prog=0x%llx vkResult=%d fnv=%016llx dispatch=%llu submission=%llu queue=%x origin=%s operation=%s groupSize=%ux%ux%u generatorXor=0x%x rawVkResult=%d attempt=%u",
        module.kind, module.stage, module.high, module.low, module.words.size(), module.program, counts.result, Fingerprint(module.words), current.dispatch, current.submission, current.queue, module.origin,
        counts.module ? "module" : "pipeline", group[0], group[1], group[2], module.generatorXor, counts.raw, attempt);
    Archive archive;
    bool complete = false;
    try {
        if (first) {
            const auto docs = Documents();
            if (docs.empty()) throw std::runtime_error("no documents");
            const auto base = docs / "PipelineEvidence-r32";
            std::filesystem::create_directory(base);
            if (std::filesystem::is_symlink(base)) throw std::runtime_error("unsafe capture directory");
            archive.root = base / (background ? "prebuild" : "first");
            if (!std::filesystem::create_directory(archive.root)) throw std::runtime_error("existing capture retained");
            archive.Save("origin.txt", std::as_bytes(std::span(metadata, std::char_traits<char>::length(metadata))));
            save(archive);
            complete = true;
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "[pipeline] capture unavailable: %.160s\n", error.what());
    } catch (...) {}
    std::fprintf(stderr, "[pipeline] result=fail %s dump=%s bytes=%zu attempts=%u concurrentBuilds=%u active=%u queued=%u retry=%u compile_us=%llu\n",
        metadata, complete ? archive.root.string().c_str() : "unavailable", archive.bytes, attempt, counts.running + counts.waiting, counts.running, counts.waiting, attempt > 0 ? attempt - 1 : 0, counts.micros);
    std::fflush(stderr);
}

template<class Capture> void Compute(Module module, bool background, Capture capture) noexcept {
    Record(module, background, [&](Archive& out) {
        if (module.words.size() > ComputePipelineCapture::MaxSpirvWords) throw std::runtime_error("compute input limit");
        const auto bytes = capture().Encode();
        out.Save("capture.aps5cp", bytes);
    });
}

}
