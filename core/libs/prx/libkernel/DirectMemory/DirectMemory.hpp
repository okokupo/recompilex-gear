#ifndef CORE_LIBS_PRX_LIBKERNEL_DIRECTMEMORY_DIRECTMEMORY_HPP
#define CORE_LIBS_PRX_LIBKERNEL_DIRECTMEMORY_DIRECTMEMORY_HPP

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <cstddef>
#include <exception>
#include <mutex>
#include <utility>
#include <vector>

#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libkernel/KernelErrors.hpp"

static constexpr size_t DIRECT_MEMORY_SIZE = 13824ULL * 1024 * 1024;
static constexpr size_t GAME_MEMORY_SIZE = 12736ULL * 1024 * 1024;
static constexpr size_t PS5_PAGE_SIZE = 0x4000;

#ifdef _WIN32
using HostSharedMemory = void*;
#else
using HostSharedMemory = int;
#endif

size_t DirectMemorySize();
int DirectMemoryAlloc(int64_t searchStart, int64_t searchEnd, size_t len, size_t alignment, int memoryType, int64_t* physOut);
void DirectMemoryFree(int64_t start, size_t len);
int64_t DirectMemorySearchEnd(int64_t searchStart, int64_t searchEnd);
bool DirectMemoryAllocationValid(int64_t searchStart, int64_t searchEnd, size_t len, size_t alignment, const int64_t* out);
bool DirectMemoryCheckedFree(int64_t start, size_t len);
enum class DirectMemoryReleaseClaim { Claimed, Refused, Busy };
DirectMemoryReleaseClaim DirectMemoryTryClaimRelease(int64_t start, size_t len, bool requireAllocated);
DirectMemoryReleaseClaim DirectMemoryAwaitReleaseClaim(int64_t start, size_t len, bool requireAllocated);
size_t DirectMemoryReleaseWaitersForTest();
bool DirectMemoryClaimRelease(int64_t start, size_t len, bool requireAllocated);
void DirectMemoryFinishRelease(int64_t start, size_t len);
void DirectMemoryAbandonRelease(int64_t start, size_t len) noexcept;
void DirectMemoryWakeReleaseClaims();
void CreateDirectMemoryBacking(int64_t start, size_t len);
bool QueryDirectMapping(std::uintptr_t address, std::uintptr_t* start, std::uintptr_t* end, std::uint64_t* offset, int* memoryType);
bool DirectMemoryAliased(std::uintptr_t address, std::size_t bytes);
GuestWriteWatch::ZeroPages DirectMemoryZeros(std::uintptr_t begin, std::uintptr_t end, std::uintptr_t low, std::uintptr_t high, std::uint64_t& renewed);
bool DirectMemoryFileBacked(std::uintptr_t begin, std::uintptr_t end);
std::size_t DirectMemoryPlainPieces(std::uintptr_t begin, std::uintptr_t end, std::pair<std::uintptr_t, std::size_t>* pieces, std::size_t capacity);
bool DirectMemoryMoveToFile(std::uintptr_t address, std::size_t bytes);
bool DirectMemoryUse(const std::uintptr_t* bounds, std::size_t count, std::uint64_t* direct, std::uint64_t* mapped);
void ForgetDirectMemory(int64_t start, size_t len);

struct DirectMemoryView {
    std::uintptr_t address;
    std::size_t bytes;
};

void UnmapDirectMemoryRange(int64_t start, size_t len);
bool DirectMemoryReleaseClaimed(std::uint64_t first, std::uint64_t last, std::uint64_t* claimEnd);
bool DirectMemoryTryAddReleaseClaim(std::uint64_t first, std::uint64_t last);
bool DirectMemoryMapHeld(std::uint64_t first, std::uint64_t last);
void DirectMemoryRemoveReleaseClaim(std::uint64_t first);
bool DirectMemoryFind(int64_t offset, bool findNext, int64_t* start, int64_t* end, int* memoryType);
void DirectMemoryRetype(int64_t start, size_t len, int memoryType);
std::unique_lock<std::mutex> DirectMemoryPoolLock();
void DirectMemoryRetypeLocked(const std::unique_lock<std::mutex>& pool, int64_t start, size_t len, int memoryType);
void DirectMemoryPauseBeforeRetypeForTest(void (*pause)());
int DirectMemoryLargestFree(int64_t searchStart, int64_t searchEnd, size_t alignment, int64_t* startOut, size_t* sizeOut);
size_t DirectMemoryFreeRun(uint64_t offset, uint64_t limit);
void RequireFixedTarget(void* addr, size_t len, int flags, size_t alignment, int prot);
bool FixedReserveValid(const void* addr, size_t len, size_t alignment);
void RequireProtectTarget(const void* addr, size_t len, int prot);
int DoMapDirect(void** addr, size_t len, int prot, int flags, int64_t physStart, size_t alignment);
int DoMapAnon(void** addr, size_t len, int prot, int flags, size_t alignment = PS5_PAGE_SIZE, bool exclusive = false, bool allowStackReplacement = false);
int DoMapFlexibleAnon(void** addr, size_t len, int prot, int flags);
int DoMapZero(void** addr, size_t len, int prot, int flags);
int DoMapFileBacked_nid_no_patch(void** addr, size_t len, int prot, int flags, int descriptor, std::uint64_t offset, size_t alignment);
void ReleaseFlexibleMappingRange(std::uintptr_t address, size_t len);
int DoMapShared(void** addr, size_t len, int prot, HostSharedMemory object);
int DoMprotect(const void* addr, size_t len, int prot, bool requireMappedStart = true);
int DoMtypeprotect(const void* addr, size_t len, int type, int prot, bool requireMappedStart = true);
int DoMunmap(void* addr, size_t len);
int DoReserveVirtual(void** addr, size_t len, int flags, size_t alignment, bool* refinedReservation = nullptr);
bool GuestProtection(uintptr_t addr, int* prot);
bool GuestReservation(std::uintptr_t addr, std::uintptr_t* start, std::uintptr_t* end);
bool GuestRangeMapped(std::uintptr_t start, std::uintptr_t end);
void ForgetJitSharedMemory(int descriptor);
void DuplicateJitSharedMemory(int from, int to);
bool IsJitSharedMemory(int descriptor);
void GuestPageTableUsage(std::uint64_t granularity, std::uint64_t* cpu_entries, std::uint64_t* gpu_entries);
#ifdef _WIN32
void MarkFileMappingPastEnd(void* addr, size_t len);
bool FileMappingPastEnd(std::uintptr_t address);
#endif

#endif

constexpr std::size_t DirectMemoryUnit = 64u * 1024u;

struct DirectMemoryBudgetParts {
    std::size_t requested;
    std::size_t capped;
    std::size_t arenaLimit;
    std::size_t physicalLimit;
};

constexpr DirectMemoryBudgetParts DirectMemoryBudgetLimits(std::size_t requested, std::size_t cap, std::size_t arenaContiguous, std::size_t physical) {
    DirectMemoryBudgetParts parts{requested, requested, 0, 0};
    if (cap != 0) parts.capped = std::min(parts.capped, cap);
    if (arenaContiguous != 0) parts.arenaLimit = arenaContiguous - arenaContiguous / 4;
    if (physical != 0) parts.physicalLimit = physical / 2;
    return parts;
}

constexpr bool IsLegacyDirectMemoryTitle(const char* titleId, const char* legacyTitles) {
    if (titleId == nullptr || legacyTitles == nullptr) return false;
    for (const char* candidate = legacyTitles; *candidate != '\0';) {
        const char* end = candidate;
        while (*end != '\0' && *end != ',') ++end;
        std::size_t length = 0;
        while (length < static_cast<std::size_t>(end - candidate) && titleId[length] != '\0' && titleId[length] == candidate[length]) ++length;
        if (titleId[length] == '\0' && candidate + length == end) return true;
        candidate = *end == ',' ? end + 1 : end;
    }
    return false;
}

constexpr std::size_t ReportedDirectMemoryBudget(const DirectMemoryBudgetParts& parts, bool legacy) {
    std::size_t budget = parts.capped;
    if (!legacy && parts.arenaLimit != 0) budget = std::min(budget, parts.arenaLimit);
    if (!legacy && parts.physicalLimit != 0) budget = std::min(budget, parts.physicalLimit);
    return budget / DirectMemoryUnit * DirectMemoryUnit;
}

constexpr std::size_t ClampDirectMemoryBudget(std::size_t requested, std::size_t arenaContiguous, std::size_t physical) {
    return ReportedDirectMemoryBudget(DirectMemoryBudgetLimits(requested, 0, arenaContiguous, physical), false);
}

constexpr std::size_t LargestMergedSpan(const std::pair<std::uint64_t, std::uint64_t>* ranges, std::size_t count) {
    std::size_t largest = 0;
    for (std::size_t index = 0; index < count;) {
        const std::uint64_t start = ranges[index].first;
        std::uint64_t end = ranges[index].second;
        while (index + 1 < count && ranges[index + 1].first <= end) {
            ++index;
            end = std::max(end, ranges[index].second);
        }
        if (end > start) largest = std::max(largest, static_cast<std::size_t>(end - start));
        ++index;
    }
    return largest;
}

constexpr std::size_t DirectMemoryArenaCapacity(std::size_t freeContiguous, std::size_t reservedSpan) {
    return std::max(freeContiguous, reservedSpan);
}

constexpr bool ReportDirectMemoryOccurrence(std::uint64_t occurrence) {
    return occurrence != 0 && (occurrence == 1 || occurrence == 10 || occurrence == 100 || occurrence == 1000 || occurrence % 10000 == 0);
}

constexpr unsigned DirectMemorySizeBucket(std::size_t bytes) {
    unsigned bucket = 0;
    while ((bytes >> bucket) > 1) ++bucket;
    return bucket;
}

constexpr std::size_t DirectMemoryReportMiB(std::size_t bytes) {
    return bytes >> 20;
}

inline std::size_t FormatDirectMemorySizeReport(char* out, std::size_t capacity, const DirectMemoryBudgetParts& parts, std::size_t arenaContiguous, std::size_t physical, std::size_t reported, const char* legacyTitleId, std::size_t freeContiguous = 0, std::size_t reservedSpan = 0) {
    char legacy[48] = "legacy-report-";
    if (legacyTitleId != nullptr) {
        constexpr std::size_t prefix = sizeof("legacy-report-") - 1;
        std::size_t i = 0;
        for (; i + 1 < sizeof(legacy) - prefix && legacyTitleId[i] != '\0'; ++i) legacy[prefix + i] = legacyTitleId[i];
        legacy[prefix + i] = '\0';
    }
    const char* limiting = legacyTitleId != nullptr ? legacy : "none";
    std::size_t smallest = parts.requested;
    if (legacyTitleId == nullptr) {
        if (parts.capped < smallest) { smallest = parts.capped; limiting = "APS5_DIRECT_MEMORY_CAP"; }
        if (parts.arenaLimit != 0 && parts.arenaLimit < smallest) { smallest = parts.arenaLimit; limiting = "arena x 3/4"; }
        if (parts.physicalLimit != 0 && parts.physicalLimit < smallest) { smallest = parts.physicalLimit; limiting = "physical memory / 2"; }
    }
    const int written = std::snprintf(out, capacity,
        "rx: direct memory: reporting %zu MiB; requested %zu MiB; limiting %s; APS5_DIRECT_MEMORY_CAP %zu MiB; arena contiguous %zu MiB, x 3/4 = %zu MiB; physical memory %zu MiB, / 2 = %zu MiB\n",
        DirectMemoryReportMiB(reported), DirectMemoryReportMiB(parts.requested), limiting, DirectMemoryReportMiB(parts.capped == parts.requested ? 0 : parts.capped),
        DirectMemoryReportMiB(arenaContiguous), DirectMemoryReportMiB(parts.arenaLimit), DirectMemoryReportMiB(physical), DirectMemoryReportMiB(parts.physicalLimit));
    if (reservedSpan != 0 && written > 0 && static_cast<std::size_t>(written) < capacity) {
        const std::size_t kept = static_cast<std::size_t>(written) - 1;
        const int added = std::snprintf(out + kept, capacity - kept, "; arena free %zu MiB, guest reservation %zu MiB\n", DirectMemoryReportMiB(freeContiguous), DirectMemoryReportMiB(reservedSpan));
        if (added > 0) return kept + static_cast<std::size_t>(added) < capacity ? kept + static_cast<std::size_t>(added) : capacity - 1;
    }
    return written < 0 ? 0 : static_cast<std::size_t>(written) < capacity ? static_cast<std::size_t>(written) : capacity - 1;
}

inline std::size_t FormatDirectMemoryCallReport(char* out, std::size_t capacity, const char* name, std::size_t bytes, int result, std::uint64_t occurrence) {
    const int written = std::snprintf(out, capacity, "rx: direct memory: %s bytes %zu (bucket 2^%u) result %d (occurrence %llu)\n",
        name != nullptr ? name : "?", bytes, DirectMemorySizeBucket(bytes), result, static_cast<unsigned long long>(occurrence));
    return written < 0 ? 0 : static_cast<std::size_t>(written) < capacity ? static_cast<std::size_t>(written) : capacity - 1;
}

std::size_t LargestContiguousGuestArena();
std::size_t LargestReservationSpan();
std::size_t HostPhysicalMemory();
std::size_t DirectMemoryBudget(std::size_t requested);
int DirectMemoryErrorFromException(const char* site, const std::exception& error) noexcept;
