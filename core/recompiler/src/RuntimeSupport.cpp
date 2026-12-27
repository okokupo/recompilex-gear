#include "rx/Runtime.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <thread>
#if !defined(_WIN32)
#include <dlfcn.h>
#if defined(__APPLE__)
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/mach_vm.h>
#endif
#endif

namespace rx {
namespace {

#if !defined(_WIN32)
bool PageIsExecutable(std::uint64_t address) noexcept {
#if defined(__APPLE__)
    mach_vm_address_t region = address;
    mach_vm_size_t size = 0;
    vm_region_basic_info_data_64_t info{};
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    if (mach_vm_region(mach_task_self(), &region, &size, VM_REGION_BASIC_INFO_64, reinterpret_cast<vm_region_info_t>(&info), &count, &object) != KERN_SUCCESS) return false;
    if (object != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), object);
    return region <= address && address - region < size && (info.protection & VM_PROT_EXECUTE) != 0;
#else
    std::FILE* maps = std::fopen("/proc/self/maps", "r");
    if (maps == nullptr) return true;
    char line[512];
    bool executable = false;
    while (std::fgets(line, sizeof(line), maps) != nullptr) {
        unsigned long long begin = 0;
        unsigned long long end = 0;
        char permissions[8] = {};
        if (std::sscanf(line, "%llx-%llx %7s", &begin, &end, permissions) != 3) continue;
        if (begin > address) break;
        if (begin <= address && address < end) {
            executable = permissions[2] == 'x';
            break;
        }
    }
    std::fclose(maps);
    return executable;
#endif
}
#endif

constexpr std::uint64_t NominalTscHz = 3500000000ull;
constexpr std::uint64_t MinWaitMicros = 64;
constexpr std::uint64_t MaxWaitMicros = 1000;

std::uint64_t TickNanos(std::uint64_t ticks) noexcept {
#if defined(__APPLE__)
    mach_timebase_info_data_t info{};
    if (mach_timebase_info(&info) != KERN_SUCCESS || info.denom == 0) return ticks;
    return ticks * info.numer / info.denom;
#elif defined(__x86_64__)
    return ticks * 1000000000ull / NominalTscHz;
#else
    return ticks;
#endif
}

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

std::uint32_t MwaitWaitMicros(std::uint32_t extensions, std::uint32_t timer) noexcept {
    std::uint64_t micros = MinWaitMicros;
    if ((extensions & 0x2) != 0 && timer != 0) micros = std::clamp<std::uint64_t>(TickNanos(timer) / 1000, MinWaitMicros, MaxWaitMicros);
    return static_cast<std::uint32_t>(micros);
}

void GuestMwait(GuestContext* context, std::uint32_t extensions, std::uint32_t timer) noexcept {
    static_cast<void>(context);
    std::this_thread::sleep_for(std::chrono::microseconds(MwaitWaitMicros(extensions, timer)));
}

void UnknownTarget(GuestContext* context, std::uint64_t address, std::uint64_t target) {
#if !defined(_WIN32)
    Dl_info info{};
    if (dladdr(reinterpret_cast<const void*>(target), &info) != 0 && info.dli_fname != nullptr) {
        const auto imageBase = reinterpret_cast<std::uint64_t>(info.dli_fbase);
        const char* imageName = info.dli_fname;
        for (const char* character = info.dli_fname; *character != '\0'; ++character)
            if (*character == '/') imageName = character + 1;
        const char* const kind = PageIsExecutable(target) ? "the target is host code in" : "the target is non-executable data in";
        std::fprintf(stderr, "rx: %s %s at offset 0x%" PRIx64 ", symbol %s, with no bridge\n", kind, imageName,
            target - reinterpret_cast<std::uint64_t>(info.dli_fbase), info.dli_sname != nullptr ? info.dli_sname : "(none)");
        if (info.dli_saddr != nullptr) {
            const auto symbolAddress = reinterpret_cast<std::uint64_t>(info.dli_saddr);
            const char* direction = target >= symbolAddress ? "+" : "-";
            const auto distance = target >= symbolAddress ? target - symbolAddress : symbolAddress - target;
            std::fprintf(stderr,
                "rx: unresolved transfer target resolves in loaded image %s at image offset 0x%" PRIx64
                ", nearest symbol %s at image offset 0x%" PRIx64 " (target delta %s0x%" PRIx64
                "); image resolution does not establish executable code or a registered bridge\n",
                imageName, target - imageBase, info.dli_sname != nullptr ? info.dli_sname : "(none)", symbolAddress - imageBase, direction, distance);
        } else {
            std::fprintf(stderr,
                "rx: unresolved transfer target resolves in loaded image %s at image offset 0x%" PRIx64
                ", with no nearest dynamic symbol; image resolution does not establish executable code or a registered bridge\n",
                imageName, target - imageBase);
        }
    }
#endif
    if (const std::uint64_t base = ModuleBaseOf(target); base != 0)
        std::fprintf(stderr, "rx: the target lies inside the registered guest image, target module offset 0x%" PRIx64 "\n", target - base);
    if (address == 0) {
        std::fprintf(stderr, "rx: host call to guest code with no translation\n");
        Stop(nullptr, "control transfer target has no translated entry or bridge", target, target);
    }
    Stop(context, "control transfer target has no translated entry or bridge", address, target);
}

#if !defined(_WIN32)
namespace {

constexpr std::size_t HostCodeSlots = 4096;

std::atomic_flag HostCodeLock;
std::uint64_t HostCodeTable[HostCodeSlots];

std::size_t HostCodeSlot(std::uint64_t address) noexcept {
    return static_cast<std::size_t>(((address >> 2) * 0x9E3779B97F4A7C15ull >> 32) % HostCodeSlots);
}

bool KnownHostCode(std::uint64_t address) noexcept {
    while (HostCodeLock.test_and_set(std::memory_order_acquire)) {
    }
    std::size_t slot = HostCodeSlot(address);
    bool known = false;
    for (std::size_t probe = 0; probe < HostCodeSlots; ++probe) {
        const std::uint64_t entry = HostCodeTable[slot];
        if (entry == 0) break;
        if (entry == address) {
            known = true;
            break;
        }
        slot = (slot + 1) % HostCodeSlots;
    }
    HostCodeLock.clear(std::memory_order_release);
    return known;
}

void RememberHostCode(std::uint64_t address) noexcept {
    while (HostCodeLock.test_and_set(std::memory_order_acquire)) {
    }
    std::size_t slot = HostCodeSlot(address);
    for (std::size_t probe = 0; probe < HostCodeSlots; ++probe) {
        const std::uint64_t entry = HostCodeTable[slot];
        if (entry == address) break;
        if (entry == 0) {
            HostCodeTable[slot] = address;
            break;
        }
        slot = (slot + 1) % HostCodeSlots;
    }
    HostCodeLock.clear(std::memory_order_release);
}

}
#endif


bool IsHostCode(std::uint64_t address) noexcept {
#if defined(_WIN32)
    static_cast<void>(address);
    return false;
#else
    if (KnownHostCode(address)) return true;
    Dl_info info{};
    if (dladdr(reinterpret_cast<const void*>(address), &info) == 0) return false;
    if (!PageIsExecutable(address)) return false;
    RememberHostCode(address);
    return true;
#endif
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
