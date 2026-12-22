#include "rx/Runtime.hpp"

#include <atomic>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>
#if !defined(_WIN32)
#include <dlfcn.h>
#endif

namespace rx {
namespace {

[[noreturn]] void Stop(GuestContext* context, const char* what, std::uint64_t address, std::uint64_t value) {
    std::fprintf(stderr, "rx: %s at guest 0x%" PRIx64 " (module offset 0x%" PRIx64 ") value 0x%" PRIx64 "\n", what, address, address - ModuleBaseOf(address), value);
    if (context != nullptr) {
        std::fprintf(stderr, "rx: rsp 0x%" PRIx64 " rax 0x%" PRIx64 " rdi 0x%" PRIx64 " rsi 0x%" PRIx64 "\n", context->gpr[Rsp], context->gpr[Rax],
            context->gpr[Rdi], context->gpr[Rsi]);
    }
    std::abort();
}

}

void Unimplemented(GuestContext* context, std::uint64_t address, const char* instruction) {
    std::fprintf(stderr, "rx: no translation for \"%s\"\n", instruction);
    Stop(context, "unimplemented instruction", address, 0);
}

void Trap(GuestContext* context, std::uint64_t address) {
    Stop(context, "trap instruction", address, 0);
}

void DivideError(GuestContext* context, std::uint64_t address) {
    Stop(context, "divide error", address, 0);
}

void UnknownTarget(GuestContext* context, std::uint64_t address, std::uint64_t target) {
#if !defined(_WIN32)
    Dl_info info{};
    if (dladdr(reinterpret_cast<const void*>(target), &info) != 0 && info.dli_fname != nullptr) {
        std::fprintf(stderr, "rx: the target is host code in %s at offset 0x%" PRIx64 ", symbol %s, with no bridge\n", info.dli_fname,
            target - reinterpret_cast<std::uint64_t>(info.dli_fbase), info.dli_sname != nullptr ? info.dli_sname : "(none)");
    }
#endif
    if (address == 0) Stop(nullptr, "host call to guest code with no translation", target, target);
    Stop(context, "branch to code with no translation", address, target);
}

namespace {

struct ExportFailureSlot {
    std::atomic<std::uint64_t> count{0};
    char key[256];
};

constexpr std::size_t ExportFailureSlots = 128;

std::atomic_flag ExportFailureLock;
ExportFailureSlot ExportFailureTable[ExportFailureSlots];
std::atomic<std::uint64_t> ExportFailureOverflow{0};

std::uint64_t HashExportFailure(const char* key) noexcept {
    std::uint64_t hash = 1469598103934665603ull;
    for (const unsigned char* cursor = reinterpret_cast<const unsigned char*>(key); *cursor != 0; ++cursor) {
        hash ^= *cursor;
        hash *= 1099511628211ull;
    }
    return hash;
}

std::string_view ExportNameOf(const char* signature) noexcept {
    const std::string_view text(signature);
    const auto start = text.find("<&");
    if (start != std::string_view::npos) {
        const auto begin = start + 2;
        const auto end = text.find_first_of(",>", begin);
        return text.substr(begin, end == std::string_view::npos ? end : end - begin);
    }
    const auto marked = text.find("auto Function = ");
    if (marked != std::string_view::npos) {
        const auto begin = marked + 16;
        const auto end = text.find(';', begin);
        return text.substr(begin, end == std::string_view::npos ? end : end - begin);
    }
    return text;
}

std::uint64_t CountExportFailure(const char* key) noexcept {
    const std::size_t length = std::strlen(key) + 1;
    std::size_t index = static_cast<std::size_t>(HashExportFailure(key)) % ExportFailureSlots;
    while (ExportFailureLock.test_and_set(std::memory_order_acquire)) {
    }
    for (std::size_t probe = 0; probe < ExportFailureSlots; ++probe) {
        ExportFailureSlot& slot = ExportFailureTable[index];
        if (slot.count.load(std::memory_order_relaxed) == 0) {
            std::memcpy(slot.key, key, length);
            const auto occurrence = slot.count.fetch_add(1, std::memory_order_relaxed) + 1;
            ExportFailureLock.clear(std::memory_order_release);
            return occurrence;
        }
        if (std::memcmp(slot.key, key, length) == 0) {
            const auto occurrence = slot.count.fetch_add(1, std::memory_order_relaxed) + 1;
            ExportFailureLock.clear(std::memory_order_release);
            return occurrence;
        }
        index = (index + 1) % ExportFailureSlots;
    }
    ExportFailureLock.clear(std::memory_order_release);
    return ExportFailureOverflow.fetch_add(1, std::memory_order_relaxed) + 1;
}

}

void ReportExportFailure(const char* signature, std::uint64_t stackPointer, const char* type, const char* what) noexcept {
    char key[sizeof(ExportFailureTable[0].key)];
    std::snprintf(key, sizeof(key), "%s|%s", signature != nullptr ? signature : "", what != nullptr ? what : "");
    const std::uint64_t occurrence = CountExportFailure(key);
    if (occurrence != 1 && occurrence != 10 && occurrence != 100 && occurrence != 1000 && occurrence % 100000 != 0) return;
    const auto name = ExportNameOf(signature != nullptr ? signature : "");
    std::fprintf(stderr, "rx: export %.*s failed with %s: %s (guest rsp 0x%" PRIx64 "; occurrence %" PRIu64 ")\n",
        static_cast<int>(name.size()), name.data(), type != nullptr ? type : "?", what != nullptr ? what : "?", stackPointer, occurrence);
}
}
