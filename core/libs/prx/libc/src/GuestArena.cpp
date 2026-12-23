#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestArenaLayout.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libc/include/HostRegionIndex.hpp"
#include "prx/libc/include/WindowsMappings.hpp"
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <exception>
#ifndef _WIN32
#include <cerrno>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/mman.h>
#endif
#ifdef __APPLE__
#include <mach/mach.h>
#include <mach/mach_vm.h>
#endif
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <map>
#include <mutex>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace GuestArena {
namespace {

std::atomic<void (*)(std::uintptr_t, std::size_t)> hostWriteHook{nullptr};

std::atomic<void (*)(std::uintptr_t, std::size_t)> hostReadHook{nullptr};

#ifdef _WIN32
std::atomic<std::uint64_t> commitGeneration{1};
std::atomic<void (*)(std::uintptr_t, std::size_t, std::uint64_t)> privateMappingObserver{nullptr};
#endif
std::atomic<void (*)(std::uintptr_t, std::size_t)> accessObserver{nullptr};

void noteAccess(const void* pointer, std::size_t bytes) {
    if (const auto callback = accessObserver.load(std::memory_order_acquire)) callback(reinterpret_cast<std::uintptr_t>(pointer), bytes);
}

constexpr std::uintptr_t GuestArenaOffset = GuestArena::GuestAddressOffset;
constexpr std::uintptr_t DefaultAllocationStart = 0x0000000200000000ull + GuestArenaOffset;
#ifdef __APPLE__
constexpr std::uintptr_t ArenaStart = DefaultAllocationStart;
#else
constexpr std::uintptr_t ArenaStart = GuestArenaOffset == 0 ? 0x10000ull : DefaultAllocationStart;
#endif
constexpr std::uintptr_t SystemReservedStart = 0x00000007FFFFC000ull + GuestArenaOffset;
constexpr std::uintptr_t SystemReservedEnd = 0x0000001000000000ull + GuestArenaOffset;
constexpr std::uintptr_t ApplicationAreaEnd = 0x000000FC00000000ull + GuestArenaOffset;

#ifdef __EMSCRIPTEN__
constexpr std::size_t EmscriptenArenaAlignment = std::size_t{1} << 32;
constexpr std::size_t EmscriptenArenaBytes = std::size_t{8} << 30;
#endif

std::uintptr_t alignUp(std::uintptr_t value, std::size_t alignment) {
    return (value + alignment - 1) & ~(static_cast<std::uintptr_t>(alignment) - 1);
}

bool Within(std::uintptr_t base, std::uintptr_t end, const void* pointer, std::size_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return base != 0 && address >= base && bytes <= end - base && address - base <= (end - base) - bytes;
}

thread_local unsigned mapperAccessDepth = 0;

#ifdef __APPLE__
// r16-diag (2026-12-24, branch diag/arena-va-probe): read-only address-space probe for the 64-448 GiB question
// (state/r16diag). It only prints: the arena state is passed by const reference and every tentative mach_vm_map is
// released with mach_vm_deallocate as soon as it succeeds. The caller wraps the whole run in try/catch, so a failure
// inside the probe cannot affect startup. Nothing else calls into this block.

using ProbeWord = unsigned long long;

constexpr std::size_t ProbeOneGiB = std::size_t{1} << 30;
constexpr std::uintptr_t ProbeLowStart = 0x0000001000000000ull;
constexpr std::uintptr_t ProbeHighEnd = 0x0000007000000000ull;

const char* ProbeKernName(kern_return_t result) {
    switch (result) {
    case KERN_SUCCESS: return "KERN_SUCCESS";
    case KERN_INVALID_ADDRESS: return "KERN_INVALID_ADDRESS";
    case KERN_PROTECTION_FAILURE: return "KERN_PROTECTION_FAILURE";
    case KERN_NO_SPACE: return "KERN_NO_SPACE";
    case KERN_INVALID_ARGUMENT: return "KERN_INVALID_ARGUMENT";
    case KERN_FAILURE: return "KERN_FAILURE";
    case KERN_RESOURCE_SHORTAGE: return "KERN_RESOURCE_SHORTAGE";
    case KERN_NO_ACCESS: return "KERN_NO_ACCESS";
    case KERN_NOT_SUPPORTED: return "KERN_NOT_SUPPORTED";
    case KERN_MEMORY_FAILURE: return "KERN_MEMORY_FAILURE";
    case KERN_MEMORY_ERROR: return "KERN_MEMORY_ERROR";
    default: return "KERN_OTHER";
    }
}

// D2/D3/D4: one tentative PROT_NONE reservation, released immediately when it succeeds.
bool ProbeTryMap(const char* step, int flags, std::uintptr_t address, std::size_t bytes) {
    mach_vm_address_t placed = address;
    const kern_return_t mapped = mach_vm_map(mach_task_self(), &placed, bytes, 0, flags, MEMORY_OBJECT_NULL, 0, FALSE, VM_PROT_NONE, VM_PROT_ALL, VM_INHERIT_DEFAULT);
    std::fprintf(stderr, "arena-probe: %s map kind=%s address=0x%llx bytes=0x%llx gib=%llu kr=%d %s placed=0x%llx\n",
        step, flags == VM_FLAGS_FIXED ? "fixed" : "anywhere", static_cast<ProbeWord>(address), static_cast<ProbeWord>(bytes),
        static_cast<ProbeWord>(bytes >> 30), static_cast<int>(mapped), ProbeKernName(mapped), static_cast<ProbeWord>(placed));
    if (mapped != KERN_SUCCESS) return false;
    const kern_return_t released = mach_vm_deallocate(mach_task_self(), placed, bytes);
    std::fprintf(stderr, "arena-probe: %s release address=0x%llx bytes=0x%llx kr=%d %s\n",
        step, static_cast<ProbeWord>(placed), static_cast<ProbeWord>(bytes), static_cast<int>(released), ProbeKernName(released));
    return true;
}

// D1: the region at or above `wanted` from the basic / extended / submap flavors; when it is a submap, up to 20 entries one level down.
void ProbeDescribeRegion(const char* step, std::uintptr_t wanted) {
    mach_vm_address_t address = wanted;
    mach_vm_size_t size = 0;
    mach_port_t object = MACH_PORT_NULL;
    vm_region_basic_info_data_64_t basic{};
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    kern_return_t result = mach_vm_region(mach_task_self(), &address, &size, VM_REGION_BASIC_INFO_64, reinterpret_cast<vm_region_info_t>(&basic), &count, &object);
    std::fprintf(stderr, "arena-probe: %s basic wanted=0x%llx start=0x%llx end=0x%llx size=0x%llx gib=%llu kr=%d %s prot=0x%x maxprot=0x%x inherit=%d shared=%d reserved=%d offset=0x%llx behavior=%d\n",
        step, static_cast<ProbeWord>(wanted), static_cast<ProbeWord>(address), static_cast<ProbeWord>(address + size), static_cast<ProbeWord>(size),
        static_cast<ProbeWord>(size >> 30), static_cast<int>(result), ProbeKernName(result), static_cast<unsigned>(basic.protection),
        static_cast<unsigned>(basic.max_protection), static_cast<int>(basic.inheritance), static_cast<unsigned>(basic.shared),
        static_cast<unsigned>(basic.reserved), static_cast<ProbeWord>(basic.offset), static_cast<int>(basic.behavior));
    if (result != KERN_SUCCESS) return;
    const std::uintptr_t outerEnd = static_cast<std::uintptr_t>(address + size);

    vm_region_extended_info_data_t extended{};
    address = wanted;
    count = VM_REGION_EXTENDED_INFO_COUNT;
    result = mach_vm_region(mach_task_self(), &address, &size, VM_REGION_EXTENDED_INFO, reinterpret_cast<vm_region_info_t>(&extended), &count, &object);
    std::fprintf(stderr, "arena-probe: %s extended kr=%d %s user_tag=%u share_mode=%u pages_resident=%u pages_dirtied=%u pages_swapped_out=%u pages_shared_now_private=%u pages_reusable=%u ref_count=%u shadow_depth=%u external_pager=%u\n",
        step, static_cast<int>(result), ProbeKernName(result), static_cast<unsigned>(extended.user_tag), static_cast<unsigned>(extended.share_mode),
        static_cast<unsigned>(extended.pages_resident), static_cast<unsigned>(extended.pages_dirtied), static_cast<unsigned>(extended.pages_swapped_out),
        static_cast<unsigned>(extended.pages_shared_now_private), static_cast<unsigned>(extended.pages_reusable), static_cast<unsigned>(extended.ref_count),
        static_cast<unsigned>(extended.shadow_depth), static_cast<unsigned>(extended.external_pager));

    vm_region_submap_info_data_64_t submap{};
    natural_t depth = 0;
    address = wanted;
    count = VM_REGION_SUBMAP_INFO_COUNT_64;
    result = mach_vm_region_recurse(mach_task_self(), &address, &size, &depth, reinterpret_cast<vm_region_recurse_info_t>(&submap), &count);
    std::fprintf(stderr, "arena-probe: %s recurse kr=%d %s start=0x%llx size=0x%llx depth=%u is_submap=%u user_tag=%u share_mode=%u pages_resident=%u pages_dirtied=%u pages_reusable=%u object_id=0x%llx object_id_full=0x%llx\n",
        step, static_cast<int>(result), ProbeKernName(result), static_cast<ProbeWord>(address), static_cast<ProbeWord>(size), static_cast<unsigned>(depth),
        static_cast<unsigned>(submap.is_submap), static_cast<unsigned>(submap.user_tag), static_cast<unsigned>(submap.share_mode),
        static_cast<unsigned>(submap.pages_resident), static_cast<unsigned>(submap.pages_dirtied), static_cast<unsigned>(submap.pages_reusable),
        static_cast<ProbeWord>(submap.object_id), static_cast<ProbeWord>(submap.object_id_full));
    if (result != KERN_SUCCESS || submap.is_submap == 0) return;

    std::uintptr_t cursor = wanted;
    for (unsigned shown = 0; shown < 20 && cursor < outerEnd; ++shown) {
        vm_region_submap_info_data_64_t inner{};
        mach_vm_address_t innerAddress = cursor;
        mach_vm_size_t innerSize = 0;
        natural_t innerDepth = 1;
        mach_msg_type_number_t innerCount = VM_REGION_SUBMAP_INFO_COUNT_64;
        const kern_return_t innerResult = mach_vm_region_recurse(mach_task_self(), &innerAddress, &innerSize, &innerDepth, reinterpret_cast<vm_region_recurse_info_t>(&inner), &innerCount);
        const std::uintptr_t innerEnd = static_cast<std::uintptr_t>(innerAddress + innerSize);
        std::fprintf(stderr, "arena-probe: %s sub[%u] start=0x%llx end=0x%llx size=0x%llx kr=%d %s depth=%u is_submap=%u prot=0x%x maxprot=0x%x user_tag=%u share_mode=%u pages_resident=%u pages_dirtied=%u pages_reusable=%u object_id=0x%llx offset=0x%llx\n",
            step, shown, static_cast<ProbeWord>(innerAddress), static_cast<ProbeWord>(innerEnd), static_cast<ProbeWord>(innerSize), static_cast<int>(innerResult),
            ProbeKernName(innerResult), static_cast<unsigned>(innerDepth), static_cast<unsigned>(inner.is_submap), static_cast<unsigned>(inner.protection),
            static_cast<unsigned>(inner.max_protection), static_cast<unsigned>(inner.user_tag), static_cast<unsigned>(inner.share_mode),
            static_cast<unsigned>(inner.pages_resident), static_cast<unsigned>(inner.pages_dirtied), static_cast<unsigned>(inner.pages_reusable),
            static_cast<ProbeWord>(inner.object_id), static_cast<ProbeWord>(inner.offset));
        if (innerResult != KERN_SUCCESS || innerAddress >= outerEnd || innerEnd <= cursor) break;
        cursor = innerEnd;
    }
}

struct ProbeRegion {
    std::uintptr_t start;
    std::uintptr_t end;
    unsigned protection;
    unsigned maxProtection;
};

// D1b/D1c: one bounded walk of the whole map with the basic flavor (the walk is read-only).
std::vector<ProbeRegion> ProbeWalkMap(bool& complete) {
    std::vector<ProbeRegion> regions;
    mach_vm_address_t address = 0;
    for (unsigned iteration = 0; iteration < 20000; ++iteration) {
        mach_vm_size_t size = 0;
        mach_port_t object = MACH_PORT_NULL;
        vm_region_basic_info_data_64_t basic{};
        mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
        if (mach_vm_region(mach_task_self(), &address, &size, VM_REGION_BASIC_INFO_64, reinterpret_cast<vm_region_info_t>(&basic), &count, &object) != KERN_SUCCESS) break;
        const std::uintptr_t start = static_cast<std::uintptr_t>(address);
        const std::uintptr_t end = start + static_cast<std::size_t>(size);
        regions.push_back({start, end, static_cast<unsigned>(basic.protection), static_cast<unsigned>(basic.max_protection)});
        if (end <= start) break;
        address = end;
        complete = iteration + 1 < 20000;
    }
    return regions;
}

void ProbeAddressSpace(const std::vector<std::pair<std::uintptr_t, std::uintptr_t>>& hostRegions, std::uintptr_t base, std::uintptr_t end,
                       const std::vector<std::pair<std::uintptr_t, std::uintptr_t>>& reservedChunks) {
    const auto snapshot = [&](const char* step) {
        std::size_t total = 0;
        for (const auto& [begin, stop] : reservedChunks) total += stop - begin;
        std::fprintf(stderr, "arena-probe: %s state base=0x%llx end=0x%llx keep=0x%llx reservedChunks_total=0x%llx reservedChunks_count=%zu hostRegions=%zu\n",
            step, static_cast<ProbeWord>(base), static_cast<ProbeWord>(end), static_cast<ProbeWord>(end), static_cast<ProbeWord>(total), reservedChunks.size(), hostRegions.size());
    };
    snapshot("D5 before");

    // D1: every host region of at least 1 GiB collected by the startup scan, then the two ends of the 64-448 GiB stretch.
    unsigned described = 0;
    for (const auto& [begin, stop] : hostRegions) {
        if (stop - begin < ProbeOneGiB || described == 16) continue;
        char step[48];
        std::snprintf(step, sizeof(step), "D1 host[%u]", described);
        ProbeDescribeRegion(step, begin);
        ++described;
    }
    ProbeDescribeRegion("D1 64GiB", ProbeLowStart);
    ProbeDescribeRegion("D1 448GiB", ProbeHighEnd);

    bool complete = false;
    const std::vector<ProbeRegion> regions = ProbeWalkMap(complete);
    std::size_t gaps = 0;
    std::size_t gapsShown = 0;
    std::uintptr_t cursor = 0;
    std::uintptr_t gapTotal = 0;
    std::uintptr_t largestGap = 0;
    std::uintptr_t largestAt = 0;
    for (const auto& region : regions) {
        if (region.start > cursor && region.start - cursor >= ProbeOneGiB) {
            ++gaps;
            gapTotal += region.start - cursor;
            if (region.start - cursor > largestGap) {
                largestGap = region.start - cursor;
                largestAt = cursor;
            }
            if (gapsShown < 40) {
                std::fprintf(stderr, "arena-probe: D1b gap start=0x%llx end=0x%llx size=0x%llx gib=%llu next_prot=0x%x\n",
                    static_cast<ProbeWord>(cursor), static_cast<ProbeWord>(region.start), static_cast<ProbeWord>(region.start - cursor),
                    static_cast<ProbeWord>((region.start - cursor) >> 30), region.protection);
                ++gapsShown;
            }
        }
        cursor = std::max(cursor, region.end);
    }
    std::fprintf(stderr, "arena-probe: D1b regions=%zu gaps_ge_1GiB=%zu shown=%zu total=0x%llx largest=0x%llx at=0x%llx walk_complete=%d\n",
        regions.size(), gaps, gapsShown, static_cast<ProbeWord>(gapTotal), static_cast<ProbeWord>(largestGap), static_cast<ProbeWord>(largestAt), complete ? 1 : 0);

    std::size_t big = 0;
    std::size_t bigShown = 0;
    for (const auto& region : regions) {
        if (region.end - region.start < (std::size_t{64} << 20)) continue;
        ++big;
        if (bigShown == 48) continue;
        ++bigShown;
        vm_region_extended_info_data_t extended{};
        mach_vm_address_t address = region.start;
        mach_vm_size_t size = 0;
        mach_port_t object = MACH_PORT_NULL;
        mach_msg_type_number_t count = VM_REGION_EXTENDED_INFO_COUNT;
        const kern_return_t result = mach_vm_region(mach_task_self(), &address, &size, VM_REGION_EXTENDED_INFO, reinterpret_cast<vm_region_info_t>(&extended), &count, &object);
        std::fprintf(stderr, "arena-probe: D1c big start=0x%llx end=0x%llx size=0x%llx mib=%llu prot=0x%x maxprot=0x%x kr=%d %s user_tag=%u share_mode=%u pages_resident=%u pages_dirtied=%u\n",
            static_cast<ProbeWord>(region.start), static_cast<ProbeWord>(region.end), static_cast<ProbeWord>(region.end - region.start),
            static_cast<ProbeWord>((region.end - region.start) >> 20), region.protection, region.maxProtection, static_cast<int>(result), ProbeKernName(result),
            static_cast<unsigned>(extended.user_tag), static_cast<unsigned>(extended.share_mode), static_cast<unsigned>(extended.pages_resident), static_cast<unsigned>(extended.pages_dirtied));
    }
    std::fprintf(stderr, "arena-probe: D1c regions_ge_64MiB=%zu shown=%zu\n", big, bigShown);

    // D2: fixed addresses inside 64-448 GiB, 1 GiB then 128 GiB each (0x5000000000 + 128 GiB ends exactly at 0x7000000000;
    // 0x6800000000 + 128 GiB would end at 0x8800000000, i.e. 96 GiB past the scan stop).
    for (const std::uintptr_t address : {0x1000000000ull, 0x1800000000ull, 0x2000000000ull, 0x3000000000ull, 0x4000000000ull, 0x5000000000ull, 0x6800000000ull}) {
        ProbeTryMap("D2", VM_FLAGS_FIXED, address, ProbeOneGiB);
        ProbeTryMap("D2", VM_FLAGS_FIXED, address, std::size_t{128} << 30);
    }
    // D2x (extra): 1 GiB inside the 32-64 GiB band the arena never tries, and at the 448 GiB scan stop.
    ProbeTryMap("D2x", VM_FLAGS_FIXED, 0x800000000ull, ProbeOneGiB);
    ProbeTryMap("D2x", VM_FLAGS_FIXED, 0xc00000000ull, ProbeOneGiB);
    ProbeTryMap("D2x", VM_FLAGS_FIXED, ProbeHighEnd, ProbeOneGiB);

    // D3: anywhere, 128 GiB. D4: only when that fails, the next sizes down.
    if (!ProbeTryMap("D3", VM_FLAGS_ANYWHERE, 0, std::size_t{128} << 30)) {
        ProbeTryMap("D4", VM_FLAGS_ANYWHERE, 0, std::size_t{64} << 30);
        ProbeTryMap("D4", VM_FLAGS_ANYWHERE, 0, std::size_t{32} << 30);
        ProbeTryMap("D4", VM_FLAGS_ANYWHERE, 0, std::size_t{16} << 30);
    }

    // D5: the stretch again and the arena state, to show that nothing above moved it.
    ProbeDescribeRegion("D5 64GiB", ProbeLowStart);
    ProbeDescribeRegion("D5 448GiB", ProbeHighEnd);
    snapshot("D5 after");
}

#endif

class Arena {
public:
    static Arena& Get() {
        static auto* arena = new Arena;
        return *arena;
    }

    bool Available() const {
        return _base != 0;
    }

    bool Contains(const void* pointer, std::size_t bytes) const {
        return Within(_base, _end, pointer, bytes) || InMapperWindow(pointer, bytes);
    }

    bool InUserWindow(const void* pointer, std::size_t bytes) const {
        return Within(_base, _end, pointer, bytes);
    }

    bool InMapperWindow(const void* pointer, std::size_t bytes) const {
        return Within(_mapperBase, _mapperEnd, pointer, bytes);
    }

    static bool OverlapsMapperWindow(const void* pointer, std::size_t bytes) {
        const auto address = reinterpret_cast<std::uintptr_t>(pointer);
        if (bytes > std::numeric_limits<std::uintptr_t>::max() - address || address >= MapperWindowStart + MapperWindowBytes) return false;
        return bytes > MapperWindowStart - std::min(address, MapperWindowStart);
    }

    std::uintptr_t MapperBase() const { return _mapperBase; }
    std::size_t MapperSize() const { return _mapperEnd - _mapperBase; }
    int MapperError() const { return _mapperError; }

    void* Allocate(std::size_t bytes, std::size_t alignment) {
        return AllocateAtOrAbove(0, bytes, alignment);
    }

    void* AllocateAtOrAbove(std::uintptr_t hint, std::size_t bytes, std::size_t alignment) {
        RequireAllocatable(alignment);
        std::lock_guard lock(_lock);
        if (hint >= _end) throw std::runtime_error("mapping address hint is above the guest address space arena");
        return Claim(FindAtOrAbove(hint, bytes, alignment), hint, bytes, alignment);
    }

    void* AllocateFromHint(std::uintptr_t hint, std::size_t bytes, std::size_t alignment) {
        RequireAllocatable(alignment);
        std::lock_guard lock(_lock);
        auto candidate = hint >= _end ? 0 : InsideSealedRegion(hint) ? HighestFreeLocked(bytes, alignment, hint) : FindAtOrAbove(hint, bytes, alignment);
        if (candidate == 0 && hint > _base) candidate = FindAtOrAbove(hint < DefaultAllocationStart ? _base : DefaultAllocationStart, bytes, alignment);
        return Claim(candidate, hint, bytes, alignment);
    }

    std::uintptr_t HighestFree(std::size_t bytes, std::size_t alignment) {
        if (_base == 0) throw std::runtime_error("guest address space arena is unavailable");
        if (bytes == 0 || alignment == 0 || (alignment & (alignment - 1)) != 0) throw std::invalid_argument("invalid guest arena window");
        std::lock_guard lock(_lock);
        return HighestFreeLocked(bytes, alignment, _base);
    }

    bool InsideSealedRegion(std::uintptr_t address) const {
        if (address >= SystemReservedStart && address < SystemReservedEnd) return false;
        return std::any_of(_sealedRegions.begin(), _sealedRegions.end(), [&](const auto& region) { return address >= region.first && address < region.second; });
    }

    std::uintptr_t HighestFreeLocked(std::size_t bytes, std::size_t alignment, std::uintptr_t floor) const {
        auto limit = _end;
        while (limit >= floor && bytes <= limit - floor) {
            const auto candidate = (limit - bytes) & ~(alignment - 1);
            if (candidate < floor) break;
            const auto next = _used.lower_bound(candidate + bytes);
            if (next == _used.begin() || std::prev(next)->second <= candidate) return candidate;
            limit = std::prev(next)->first;
        }
        return 0;
    }

    bool NextUsed(std::uintptr_t address, std::uintptr_t* start, std::uintptr_t* end) {
        std::lock_guard lock(_lock);
        auto it = _used.upper_bound(address);
        if (it != _used.begin() && std::prev(it)->second > address) --it;
        if (it == _used.end()) return false;
        *start = it->first;
        *end = it->second;
        return true;
    }

    bool MarkUsedForCommit(const void* pointer, std::size_t bytes) {
        std::lock_guard lock(_lock);
        const auto start = reinterpret_cast<std::uintptr_t>(pointer);
        const auto end = start + bytes;
        const auto exact = _used.find(start);
        if (exact != _used.end() && exact->second >= end) return false;
        const auto next = _used.lower_bound(start);
        if ((next != _used.end() && next->first < end) || (next != _used.begin() && std::prev(next)->second > start)) {
            char message[160];
            std::snprintf(message, sizeof(message), "guest arena commit 0x%llx+0x%zx overlaps a used range", static_cast<unsigned long long>(start), bytes);
            throw std::runtime_error(message);
        }
        _used.emplace(start, end);
        return true;
    }

    void MarkUsed(const void* pointer, std::size_t bytes) {
        std::lock_guard lock(_lock);
        const auto start = reinterpret_cast<std::uintptr_t>(pointer);
        const auto next = _used.lower_bound(start);
        if ((next != _used.end() && next->first < start + bytes) || (next != _used.begin() && std::prev(next)->second > start)) {
            char message[160];
            std::snprintf(message, sizeof(message), "fixed guest mapping 0x%llx+0x%zx overlaps %s", static_cast<unsigned long long>(start), bytes, OverlapsHostRegion(start, bytes) ? "a host region in the guest arena" : "a guest arena range");
            throw std::runtime_error(message);
        }
        _used.emplace(start, start + bytes);
    }

    void Release(const void* pointer, std::size_t bytes) {
        std::lock_guard lock(_lock);
        const auto start = reinterpret_cast<std::uintptr_t>(pointer);
        const auto end = start + bytes;
#ifdef __EMSCRIPTEN__
        NoteDirtyLocked(start, end);
#endif
        _occupiedPrefixEnd = std::min(_occupiedPrefixEnd, std::max(_base, start));
        _occupiedDefaultPrefixEnd = std::min(_occupiedDefaultPrefixEnd, std::max(DefaultAllocationStart, start));
        auto it = _used.upper_bound(start);
        if (it != _used.begin()) --it;
        while (it != _used.end() && it->first < end) {
            const auto rangeStart = it->first;
            const auto rangeEnd = it->second;
            if (rangeEnd <= start) {
                ++it;
                continue;
            }
            it = _used.erase(it);
            if (rangeStart < start) _used.emplace(rangeStart, start);
            if (rangeEnd > end) _used.emplace(end, rangeEnd);
        }
        for (const auto& [holeStart, holeEnd] : _holes) {
            if (holeStart < end && start < holeEnd) _used.emplace(holeStart, holeEnd);
        }
    }

private:
    Arena() {
#if defined(__EMSCRIPTEN__)
        void* const region = std::aligned_alloc(EmscriptenArenaAlignment, EmscriptenArenaBytes);
        if (region == nullptr) throw std::runtime_error("guest arena: cannot reserve the guest range in WebAssembly memory");
        _base = reinterpret_cast<std::uintptr_t>(region);
        _end = _base + EmscriptenArenaBytes;
#elif defined(__linux__) || defined(__APPLE__)
        SeedHostUsedRanges();
#elif defined(_WIN32)
        _writeWatched = std::getenv("APS5_NO_WRITE_WATCH") == nullptr;
        SYSTEM_INFO system{};
        GetSystemInfo(&system);
        const std::uintptr_t granularity = system.dwAllocationGranularity;
        const std::uintptr_t end = ApplicationAreaEnd;
        std::uint32_t retries = 0;
        for (std::uintptr_t cursor = ArenaStart; cursor < end;) {
            MEMORY_BASIC_INFORMATION info{};
            if (VirtualQuery(reinterpret_cast<const void*>(cursor), &info, sizeof(info)) == 0) throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "query the guest arena range");
            const auto regionEnd = std::min(end, reinterpret_cast<std::uintptr_t>(info.BaseAddress) + info.RegionSize);
            const auto first = info.State == MEM_FREE ? std::min(regionEnd, alignUp(cursor, granularity)) : regionEnd;
            const auto last = std::max(first, regionEnd & ~(granularity - 1));
            if (first < last && WindowsMappings::Get().Reserve(reinterpret_cast<void*>(first), last - first) == nullptr) {
                const auto error = GetLastError();
                if (error == ERROR_INVALID_ADDRESS && ++retries < 64u) continue;
                throw std::system_error(static_cast<int>(error), std::system_category(), "reserve the guest arena range");
            }
            retries = 0;
            if (cursor < first) _holes.emplace_back(cursor, first);
            if (last < regionEnd) _holes.emplace_back(last, regionEnd);
            cursor = regionEnd;
        }
        _hostRegions = _holes;
        if (std::getenv("APS5_NO_HOST_REGION_INDEX") == nullptr) _hostIndex.Build(_hostRegions);
        _holes.emplace_back(SystemReservedStart, SystemReservedEnd);
        for (const auto& [holeStart, holeEnd] : _holes) _used.emplace(holeStart, holeEnd);
        _base = ArenaStart;
        _end = end;
        const bool mapperReserved = WindowsMappings::Get().Reserve(reinterpret_cast<void*>(MapperWindowStart), MapperWindowBytes) != nullptr;
        RecordMapperWindow(mapperReserved, mapperReserved ? 0 : static_cast<int>(GetLastError()));
#endif
    }

    void RecordMapperWindow(bool reserved, int error) {
        _mapperError = error;
        if (!reserved) return;
        _mapperBase = MapperWindowStart;
        _mapperEnd = MapperWindowStart + MapperWindowBytes;
    }

#if defined(__linux__)
    static std::vector<std::pair<std::uintptr_t, std::uintptr_t>> HostMappings() {
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> mappings;
        std::ifstream maps("/proc/self/maps");
        if (!maps.is_open()) throw std::runtime_error("guest arena: cannot open /proc/self/maps");
        std::string line;
        while (std::getline(maps, line)) {
            std::istringstream fields(line);
            std::uintptr_t begin = 0, end = 0;
            char dash = 0;
            if (!(fields >> std::hex >> begin >> dash >> end) || dash != '-' || end <= begin) throw std::runtime_error("guest arena: malformed /proc/self/maps line: " + line);
            mappings.emplace_back(begin, end);
        }
        return mappings;
    }

    static int ReserveNoReplace(std::uintptr_t address, std::size_t bytes) {
        void* const wanted = reinterpret_cast<void*>(address);
        void* const placed = mmap(wanted, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
        if (placed == wanted) return 0;
        if (placed == MAP_FAILED) return errno;
        munmap(placed, bytes);
        return EINVAL;
    }
#elif defined(__APPLE__)
    static std::vector<std::pair<std::uintptr_t, std::uintptr_t>> HostMappings(std::vector<std::pair<std::uintptr_t, std::uintptr_t>>* sealed = nullptr) {
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> mappings;
        mach_vm_address_t address = ArenaStart;
        while (address < ApplicationAreaEnd) {
            mach_vm_size_t size = 0;
            vm_region_basic_info_data_64_t info{};
            mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
            mach_port_t object = MACH_PORT_NULL;
            const kern_return_t result = mach_vm_region(mach_task_self(), &address, &size, VM_REGION_BASIC_INFO_64, reinterpret_cast<vm_region_info_t>(&info), &count, &object);
            if (result == KERN_INVALID_ADDRESS) break;
            if (result != KERN_SUCCESS) throw std::runtime_error("guest arena: mach_vm_region failed");
            mappings.emplace_back(static_cast<std::uintptr_t>(address), static_cast<std::uintptr_t>(address + size));
            if (sealed != nullptr && info.max_protection == VM_PROT_NONE) sealed->push_back(mappings.back());
            address += size;
        }
        return mappings;
    }

    static int ReserveNoReplace(std::uintptr_t address, std::size_t bytes) {
        mach_vm_address_t wanted = address;
        const kern_return_t result = mach_vm_map(mach_task_self(), &wanted, bytes, 0, VM_FLAGS_FIXED, MEMORY_OBJECT_NULL, 0, FALSE, VM_PROT_NONE, VM_PROT_ALL, VM_INHERIT_DEFAULT);
        if (result == KERN_SUCCESS) return 0;
        return result == KERN_NO_SPACE ? EEXIST : ENOMEM;
    }
#endif

#if defined(__linux__) || defined(__APPLE__)
    void SeedHostUsedRanges() {
#ifdef __APPLE__
        std::uintptr_t largestHostStart = 0;
        std::uintptr_t largestHostEnd = 0;
        for (const auto& [begin, end] : HostMappings(&_sealedRegions)) {
            if (begin < ApplicationAreaEnd && end > ArenaStart && end - begin > largestHostEnd - largestHostStart) {
                largestHostStart = begin;
                largestHostEnd = end;
            }
#else
        for (const auto& [begin, end] : HostMappings()) {
#endif
            if (end <= ArenaStart || begin >= ApplicationAreaEnd) continue;
            const auto first = std::max(begin, ArenaStart);
            const auto last = std::min(end, ApplicationAreaEnd);
            if (first < SystemReservedStart) _used.emplace(first, std::min(last, SystemReservedStart));
            if (last > SystemReservedEnd) _used.emplace(std::max(first, SystemReservedEnd), last);
            _hostRegions.emplace_back(first, last);
        }
        _used.emplace(SystemReservedStart, SystemReservedEnd);
        _hostRegions.emplace_back(SystemReservedStart, SystemReservedEnd);
        const std::uintptr_t end = ReserveFreeRanges();
        _base = ArenaStart;
        _end = end;
#ifdef __APPLE__
        std::fprintf(stderr, "guest arena: base=0x%zx end=0x%zx firstReserved=0x%zx hostRanges=%zu sealed=%zu\n",
            static_cast<std::size_t>(_base), static_cast<std::size_t>(_end),
            _reservedChunks.empty() ? std::size_t{0} : static_cast<std::size_t>(_reservedChunks.front().first),
            _hostRegions.size(), _sealedRegions.size());
        std::fprintf(stderr, "guest arena: largestHostStart=0x%zx largestHostEnd=0x%zx bytes=0x%zx\n",
            static_cast<std::size_t>(largestHostStart), static_cast<std::size_t>(largestHostEnd),
            static_cast<std::size_t>(largestHostEnd - largestHostStart));
        try {
            ProbeAddressSpace(_hostRegions, _base, _end, _reservedChunks);
        } catch (const std::exception& error) {
            std::fprintf(stderr, "arena-probe: error exception: %s\n", error.what());
        } catch (...) {
            std::fprintf(stderr, "arena-probe: error unknown exception\n");
        }
        _reservedChunks.clear();
#endif
        const int mapperError = ReserveNoReplace(MapperWindowStart, MapperWindowBytes);
        RecordMapperWindow(mapperError == 0, mapperError);
    }

    std::uintptr_t TryReserve(std::vector<std::pair<std::uintptr_t, std::uintptr_t>>& occupied, std::uintptr_t from, std::uintptr_t to) {
        constexpr std::uintptr_t kChunk = 1ULL << 30;
        for (std::uintptr_t cursor = from; cursor < to; cursor += kChunk) {
            const auto end = std::min(cursor + kChunk, to);
            const int failed = ReserveNoReplace(cursor, end - cursor);
            if (failed == 0) {
#ifdef __APPLE__
                _reservedChunks.emplace_back(cursor, end);
#endif
                continue;
            }
            if (failed != EEXIST) {
                if (cursor < DefaultAllocationStart && (failed == EACCES || failed == EPERM)) {
                    occupied.emplace_back(cursor, end);
                    continue;
                }
#ifdef __APPLE__
                if (failed == ENOMEM && cursor > DefaultAllocationStart) return cursor;
#endif
                char message[128];
                std::snprintf(message, sizeof(message), "guest arena: cannot reserve 0x%llx+0x%llx",
                    static_cast<unsigned long long>(cursor), static_cast<unsigned long long>(end - cursor));
                throw std::system_error(failed, std::system_category(), message);
            }
            occupied.emplace_back(cursor, end);
        }
        return 0;
    }

#ifdef __APPLE__
    std::uintptr_t ShareHostAddressSpace(std::uintptr_t hostEnd) {
        const auto keep = SharedArenaEnd(_reservedChunks, ArenaStart, vm_page_size);
        std::size_t reserved = 0;
        std::size_t returned = 0;
        for (const auto& [begin, end] : _reservedChunks) {
            reserved += end - begin;
            if (end <= keep) continue;
            const auto start = std::max(begin, keep);
            if (mach_vm_deallocate(mach_task_self(), start, end - start) != KERN_SUCCESS)
                throw std::runtime_error("guest arena: cannot return address space to the host");
            returned += end - start;
        }
        std::fprintf(stderr, "guest arena: hostEnd=0x%zx reserved=0x%zx returned=0x%zx\n",
            static_cast<std::size_t>(hostEnd), reserved, returned);
        return keep;
    }
#endif

    std::uintptr_t ReserveFreeRanges() {
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> occupied;
        std::uintptr_t cursor = ArenaStart;
        std::uintptr_t hostEnd = 0;
        for (const auto& [usedStart, usedEnd] : _used) {
            if (usedStart > ApplicationAreaEnd) break;
            if (usedStart > cursor) hostEnd = TryReserve(occupied, cursor, std::min(usedStart, ApplicationAreaEnd));
            if (hostEnd != 0) break;
            if (usedEnd > cursor) cursor = usedEnd;
            if (cursor >= ApplicationAreaEnd) break;
        }
        if (hostEnd == 0 && cursor < ApplicationAreaEnd) hostEnd = TryReserve(occupied, cursor, ApplicationAreaEnd);
        for (const auto& [from, to] : occupied) {
            _used.emplace(from, to);
            _hostRegions.emplace_back(from, to);
        }
#ifdef __APPLE__
        if (hostEnd != 0) return ShareHostAddressSpace(hostEnd);
#endif
        return ApplicationAreaEnd;
    }
#endif

#ifdef __EMSCRIPTEN__
    void NoteDirtyLocked(std::uintptr_t start, std::uintptr_t end) {
        auto it = _dirty.upper_bound(start);
        if (it != _dirty.begin() && std::prev(it)->second >= start) --it;
        while (it != _dirty.end() && it->first <= end) {
            start = std::min(start, it->first);
            end = std::max(end, it->second);
            it = _dirty.erase(it);
        }
        _dirty.emplace(start, end);
    }

public:
    void NoteDirty(const void* pointer, std::size_t bytes) {
        std::lock_guard lock(_lock);
        const auto start = reinterpret_cast<std::uintptr_t>(pointer);
        NoteDirtyLocked(start, start + bytes);
    }

    void ZeroDirty(void* pointer, std::size_t bytes) {
        std::lock_guard lock(_lock);
        const auto start = reinterpret_cast<std::uintptr_t>(pointer);
        const auto end = start + bytes;
        auto it = _dirty.upper_bound(start);
        if (it != _dirty.begin() && std::prev(it)->second > start) --it;
        while (it != _dirty.end() && it->first < end) {
            const auto [dirtyStart, dirtyEnd] = *it;
            const auto first = std::max(dirtyStart, start);
            const auto last = std::min(dirtyEnd, end);
            std::memset(reinterpret_cast<void*>(first), 0, last - first);
            it = _dirty.erase(it);
            if (dirtyStart < first) _dirty.emplace(dirtyStart, first);
            if (dirtyEnd > last) it = _dirty.emplace(last, dirtyEnd).first;
        }
    }

private:
    std::map<std::uintptr_t, std::uintptr_t> _dirty;
#endif

    std::mutex _lock;
    std::map<std::uintptr_t, std::uintptr_t> _used;
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> _holes;
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> _hostRegions;
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> _sealedRegions;
#ifdef __APPLE__
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> _reservedChunks;
#endif
    HostRegionIndex _hostIndex;
    void RequireAllocatable(std::size_t alignment) const {
        if (_base == 0) throw std::runtime_error("guest address space arena is unavailable");
        if (alignment == 0 || (alignment & (alignment - 1)) != 0) throw std::invalid_argument("invalid guest arena alignment");
    }

    std::uintptr_t FindAtOrAbove(std::uintptr_t hint, std::size_t bytes, std::size_t alignment) {
        const auto first = hint == 0 ? DefaultAllocationStart : std::max(_base, hint);
        auto& prefixEnd = first >= DefaultAllocationStart ? _occupiedDefaultPrefixEnd : _occupiedPrefixEnd;
        std::uintptr_t candidate = alignUp(bytes == 0 ? first : std::max(prefixEnd, first), alignment);
        auto it = _used.upper_bound(candidate);
        if (it != _used.begin() && std::prev(it)->second > candidate) --it;
        for (; it != _used.end(); ++it) {
            const auto& [start, end] = *it;
            if (candidate <= _end && bytes <= _end - candidate && candidate + bytes <= start) break;
            if (start <= prefixEnd) prefixEnd = std::max(prefixEnd, end);
            candidate = std::max(candidate, alignUp(end, alignment));
        }
        if (candidate > _end || bytes > _end - candidate) return 0;
        return candidate;
    }

    void* Claim(std::uintptr_t candidate, std::uintptr_t hint, std::size_t bytes, std::size_t alignment) {
        if (candidate == 0) {
            std::size_t freeBytes = 0;
            std::size_t largest = 0;
            std::size_t gaps = 0;
            auto cursor = std::max(_base, DefaultAllocationStart);
            const auto account = [&](std::uintptr_t limit) {
                if (limit <= cursor) return;
                ++gaps;
                freeBytes += limit - cursor;
                const auto aligned = alignUp(cursor, alignment);
                if (aligned < limit) largest = std::max(largest, static_cast<std::size_t>(limit - aligned));
            };
            for (const auto& [start, end] : _used) {
                if (start >= _end) break;
                account(start);
                cursor = std::max(cursor, end);
            }
            account(_end);
            std::fprintf(stderr, "guest arena exhausted: base=0x%zx end=0x%zx hint=0x%zx bytes=0x%zx alignment=0x%zx defaultFree=0x%zx largestAligned=0x%zx gaps=%zu hostRanges=%zu\n",
                static_cast<std::size_t>(_base), static_cast<std::size_t>(_end), static_cast<std::size_t>(hint), bytes, alignment,
                freeBytes, largest, gaps, _hostRegions.size());
            throw std::system_error(std::make_error_code(std::errc::not_enough_memory), "guest address space arena exhausted");
        }
        _used.emplace(candidate, candidate + bytes);
        return reinterpret_cast<void*>(candidate);
    }

    std::uintptr_t _base = 0;
    std::uintptr_t _end = 0;
    std::uintptr_t _mapperBase = 0;
    std::uintptr_t _mapperEnd = 0;
    int _mapperError = 0;
    std::uintptr_t _occupiedPrefixEnd = ArenaStart;
    std::uintptr_t _occupiedDefaultPrefixEnd = DefaultAllocationStart;
    bool _writeWatched = false;

public:
    std::uintptr_t Base() const { return _base; }
    std::size_t Size() const { return _end - _base; }
    bool WriteWatched() const { return _writeWatched; }
    bool OverlapsHostRegion(std::uintptr_t start, std::size_t bytes) const {
        return _hostIndex.Overlaps(_hostRegions, start, bytes);
    }
    const std::vector<std::pair<std::uintptr_t, std::uintptr_t>>& HostRegions() const { return _hostRegions; }
    bool HostRegionIndexActive() const { return _hostIndex.Active(); }

#ifndef _WIN32
    void ReleaseHostRegion(const void* pointer, std::size_t bytes) {
#ifdef __EMSCRIPTEN__
        throw std::runtime_error("guest arena: host region release is unsupported in WebAssembly");
#else
        Release(pointer, bytes);
        std::lock_guard lock(_lock);
        const auto start = reinterpret_cast<std::uintptr_t>(pointer);
        const auto end = start + bytes;
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> kept;
        for (const auto& [regionStart, regionEnd] : _hostRegions) {
            if (regionEnd <= start || regionStart >= end) {
                kept.emplace_back(regionStart, regionEnd);
                continue;
            }
            if (regionStart < start) kept.emplace_back(regionStart, start);
            if (regionEnd > end) kept.emplace_back(end, regionEnd);
        }
        _hostRegions = std::move(kept);
        static_cast<void>(ReserveNoReplace(start, bytes));
#endif
    }
#endif
};

const bool g_reserved = (Arena::Get(), true);

}

bool GuestArenaAvailable_nid_postfix() {
    return Arena::Get().Available();
}

bool GuestArenaContains_nid_postfix(const void* pointer, std::size_t bytes) {
    return Arena::Get().Contains(pointer, bytes);
}

void* GuestArenaAllocate_nid_postfix(std::size_t bytes, std::size_t alignment) {
    return Arena::Get().Allocate(bytes, alignment);
}

void* GuestArenaAllocateAtOrAbove_nid_postfix(std::uintptr_t hint, std::size_t bytes, std::size_t alignment) {
    return Arena::Get().AllocateAtOrAbove(hint, bytes, alignment);
}

void* GuestArenaAllocateFromHint_nid_postfix(std::uintptr_t hint, std::size_t bytes, std::size_t alignment) {
    return Arena::Get().AllocateFromHint(hint, bytes, alignment);
}

std::uintptr_t GuestArenaHighestFree_nid_no_patch(std::size_t bytes, std::size_t alignment) {
    return Arena::Get().HighestFree(bytes, alignment);
}

bool GuestArenaNextUsed_nid_no_patch(std::uintptr_t address, std::uintptr_t* start, std::uintptr_t* end) {
    return Arena::Get().NextUsed(address, start, end);
}

void GuestArenaMarkUsed_nid_postfix(const void* pointer, std::size_t bytes) {
    Arena::Get().MarkUsed(pointer, bytes);
}

void GuestArenaRelease_nid_postfix(const void* pointer, std::size_t bytes) {
    Arena::Get().Release(pointer, bytes);
}

void GuestArenaRange_nid_postfix(std::uintptr_t* base, std::size_t* bytes) {
    *base = Arena::Get().Base();
    *bytes = Arena::Get().Size();
}

void GuestArenaMapperWindow_nid_no_patch(std::uintptr_t* base, std::size_t* bytes, int* error) {
    *base = Arena::Get().MapperBase();
    *bytes = Arena::Get().MapperSize();
    *error = Arena::Get().MapperError();
}

bool GuestArenaMapperOnly_nid_no_patch(const void* pointer, std::size_t bytes) {
    return mapperAccessDepth == 0 && Arena::OverlapsMapperWindow(pointer, bytes);
}

void GuestArenaBeginMapperAccess_nid_no_patch() {
    ++mapperAccessDepth;
}

void GuestArenaEndMapperAccess_nid_no_patch() {
    --mapperAccessDepth;
}

void GuestArenaRequireMapperAccess_nid_no_patch(const void* pointer, std::size_t bytes) {
    if (!GuestArenaMapperOnly_nid_no_patch(pointer, bytes)) return;
    char message[160];
    std::snprintf(message, sizeof(message), "a title's fixed mapping 0x%llx+0x%zx inside the AMM virtual address range", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(pointer)), bytes);
    NotImplemented_nid_no_patch(message);
}

bool GuestArenaFixedTarget_nid_no_patch(const void* pointer, std::size_t bytes) {
    GuestArenaRequireMapperAccess_nid_no_patch(pointer, bytes);
    const auto& arena = Arena::Get();
    return arena.InUserWindow(pointer, bytes) || (mapperAccessDepth != 0 && arena.InMapperWindow(pointer, bytes));
}

namespace {

std::invalid_argument OutsideArena(const char* operation, const void* pointer, std::size_t bytes) {
    char message[128];
    std::snprintf(message, sizeof(message), "%s 0x%llx+0x%zx outside the guest arena", operation, static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(pointer)), bytes);
    return std::invalid_argument(message);
}

}

#ifdef _WIN32
extern "C" {
int GuardedCopy(std::uintptr_t source, void* destination, std::size_t bytes);
int GuardedCompare(std::uintptr_t source, const void* expected, std::size_t bytes);
int GuardedCopyAvx2(std::uintptr_t source, void* destination, std::size_t bytes);
int GuardedCompareAvx2(std::uintptr_t source, const void* expected, std::size_t bytes);
extern const char GuardedCopyAvx2Load[];
extern const char GuardedCopyAvx2HighLoad[];
extern const char GuardedCompareAvx2Load[];
extern const char GuardedCompareAvx2HighLoad[];
extern const char GuardedCopyWideLoad[];
extern const char GuardedCopyByteLoad[];
extern const char GuardedCompareWideLoad[];
extern const char GuardedCompareByteLoad[];
extern const char GuardedReadFailed[];
extern const char GuardedReadFailedAvx2[];
int GuardedDigestStripes(std::uintptr_t source, std::uint64_t* lanes, std::size_t bytes);
extern const char GuardedDigestLoads[];
extern const char GuardedDigestLoadsEnd[];
int GuardedStore(std::uintptr_t destination, const void* source, std::size_t bytes);
extern const char GuardedStoreWideStore[];
extern const char GuardedStoreByteStore[];
extern const char GuardedWriteFailed[];
}

asm(".text\n"
    ".seh_proc GuardedCopy\n"
    "GuardedCopy:\n"
    ".seh_endprologue\n"
    "    leaq (%rcx,%r8), %r9\n"
    "    subq %rcx, %rdx\n"
    "    jmp 2f\n"
    "GuardedCopyWideLoad:\n"
    "1:  movdqu (%rcx), %xmm0\n"
    "    movdqu %xmm0, (%rcx,%rdx)\n"
    "    addq $16, %rcx\n"
    "GuardedCopyTail:\n"
    "2:  leaq 16(%rcx), %rax\n"
    "    cmpq %r9, %rax\n"
    "    jbe 1b\n"
    "    jmp 4f\n"
    "GuardedCopyByteLoad:\n"
    "3:  movzbl (%rcx), %eax\n"
    "    movb %al, (%rcx,%rdx)\n"
    "    incq %rcx\n"
    "4:  cmpq %r9, %rcx\n"
    "    jb 3b\n"
    "    xorl %eax, %eax\n"
    "    ret\n"
    ".seh_endproc\n"
    ".seh_proc GuardedCompare\n"
    "GuardedCompare:\n"
    ".seh_endprologue\n"
    "    leaq (%rcx,%r8), %r9\n"
    "    subq %rcx, %rdx\n"
    "    jmp 2f\n"
    "GuardedCompareWideLoad:\n"
    "1:  movdqu (%rcx), %xmm0\n"
    "    movdqu (%rcx,%rdx), %xmm1\n"
    "    pcmpeqb %xmm1, %xmm0\n"
    "    pmovmskb %xmm0, %eax\n"
    "    cmpl $0xffff, %eax\n"
    "    jne 5f\n"
    "    addq $16, %rcx\n"
    "GuardedCompareTail:\n"
    "2:  leaq 16(%rcx), %rax\n"
    "    cmpq %r9, %rax\n"
    "    jbe 1b\n"
    "    jmp 4f\n"
    "GuardedCompareByteLoad:\n"
    "3:  movzbl (%rcx), %eax\n"
    "    cmpb (%rcx,%rdx), %al\n"
    "    jne 5f\n"
    "    incq %rcx\n"
    "4:  cmpq %r9, %rcx\n"
    "    jb 3b\n"
    "    xorl %eax, %eax\n"
    "    ret\n"
    "5:  movl $1, %eax\n"
    "    ret\n"
    "GuardedReadFailed:\n"
    "    movl $-1, %eax\n"
    "    ret\n"
    ".seh_endproc\n"
    ".seh_proc GuardedCopyAvx2\n"
    "GuardedCopyAvx2:\n"
    ".seh_endprologue\n"
    "    leaq (%rcx,%r8), %r9\n"
    "    subq %rcx, %rdx\n"
    "    jmp 2f\n"
    "GuardedCopyAvx2Load:\n"
    "1:  vmovdqu (%rcx), %ymm0\n"
    "GuardedCopyAvx2HighLoad:\n"
    "    vmovdqu 32(%rcx), %ymm1\n"
    "    vmovdqu %ymm0, (%rcx,%rdx)\n"
    "    vmovdqu %ymm1, 32(%rcx,%rdx)\n"
    "    addq $64, %rcx\n"
    "2:  leaq 64(%rcx), %rax\n"
    "    cmpq %r9, %rax\n"
    "    jbe 1b\n"
    "    vzeroupper\n"
    "    jmp GuardedCopyTail\n"
    ".seh_endproc\n"
    ".seh_proc GuardedCompareAvx2\n"
    "GuardedCompareAvx2:\n"
    ".seh_endprologue\n"
    "    leaq (%rcx,%r8), %r9\n"
    "    subq %rcx, %rdx\n"
    "    jmp 2f\n"
    "GuardedCompareAvx2Load:\n"
    "1:  vmovdqu (%rcx), %ymm0\n"
    "GuardedCompareAvx2HighLoad:\n"
    "    vmovdqu 32(%rcx), %ymm1\n"
    "    vpcmpeqb (%rcx,%rdx), %ymm0, %ymm0\n"
    "    vpcmpeqb 32(%rcx,%rdx), %ymm1, %ymm1\n"
    "    vpand %ymm1, %ymm0, %ymm0\n"
    "    vpmovmskb %ymm0, %eax\n"
    "    cmpl $-1, %eax\n"
    "    jne 3f\n"
    "    addq $64, %rcx\n"
    "2:  leaq 64(%rcx), %rax\n"
    "    cmpq %r9, %rax\n"
    "    jbe 1b\n"
    "    vzeroupper\n"
    "    jmp GuardedCompareTail\n"
    "3:  vzeroupper\n"
    "    movl $1, %eax\n"
    "    ret\n"
    "GuardedReadFailedAvx2:\n"
    "    vzeroupper\n"
    "    movl $-1, %eax\n"
    "    ret\n"
    ".seh_endproc\n");

asm(".section .rdata,\"dr\"\n"
    ".p2align 3\n"
    "GuardedDigestPrime1:\n"
    "    .quad 0x9e3779b185ebca87\n"
    "GuardedDigestPrime2:\n"
    "    .quad 0xc2b2ae3d27d4eb4f\n"
    ".text\n"
    ".seh_proc GuardedDigestStripes\n"
    "GuardedDigestStripes:\n"
    ".seh_endprologue\n"
    "    leaq (%rcx,%r8), %r9\n"
    "    movq %rdx, %xmm0\n"
    "    movq (%rdx), %r8\n"
    "    movq 8(%rdx), %r10\n"
    "    movq 16(%rdx), %r11\n"
    "    movq 24(%rdx), %rdx\n"
    "    jmp 2f\n"
    "GuardedDigestLoads:\n"
    "1:  movq (%rcx), %rax\n"
    "    imulq GuardedDigestPrime2(%rip), %rax\n"
    "    addq %rax, %r8\n"
    "    rolq $31, %r8\n"
    "    imulq GuardedDigestPrime1(%rip), %r8\n"
    "    movq 8(%rcx), %rax\n"
    "    imulq GuardedDigestPrime2(%rip), %rax\n"
    "    addq %rax, %r10\n"
    "    rolq $31, %r10\n"
    "    imulq GuardedDigestPrime1(%rip), %r10\n"
    "    movq 16(%rcx), %rax\n"
    "    imulq GuardedDigestPrime2(%rip), %rax\n"
    "    addq %rax, %r11\n"
    "    rolq $31, %r11\n"
    "    imulq GuardedDigestPrime1(%rip), %r11\n"
    "    movq 24(%rcx), %rax\n"
    "    imulq GuardedDigestPrime2(%rip), %rax\n"
    "    addq %rax, %rdx\n"
    "    rolq $31, %rdx\n"
    "    imulq GuardedDigestPrime1(%rip), %rdx\n"
    "    addq $32, %rcx\n"
    "GuardedDigestLoadsEnd:\n"
    "2:  cmpq %r9, %rcx\n"
    "    jb 1b\n"
    "    movq %xmm0, %rax\n"
    "    movq %r8, (%rax)\n"
    "    movq %r10, 8(%rax)\n"
    "    movq %r11, 16(%rax)\n"
    "    movq %rdx, 24(%rax)\n"
    "    xorl %eax, %eax\n"
    "    ret\n"
    ".seh_endproc\n");

asm(".text\n"
    ".seh_proc GuardedStore\n"
    "GuardedStore:\n"
    ".seh_endprologue\n"
    "    leaq (%rcx,%r8), %r9\n"
    "    subq %rcx, %rdx\n"
    "    jmp 2f\n"
    "1:  movdqu (%rcx,%rdx), %xmm0\n"
    "GuardedStoreWideStore:\n"
    "    movdqu %xmm0, (%rcx)\n"
    "    addq $16, %rcx\n"
    "2:  leaq 16(%rcx), %rax\n"
    "    cmpq %r9, %rax\n"
    "    jbe 1b\n"
    "    jmp 4f\n"
    "3:  movzbl (%rcx,%rdx), %eax\n"
    "GuardedStoreByteStore:\n"
    "    movb %al, (%rcx)\n"
    "    incq %rcx\n"
    "4:  cmpq %r9, %rcx\n"
    "    jb 3b\n"
    "    xorl %eax, %eax\n"
    "    ret\n"
    "GuardedWriteFailed:\n"
    "    movl $-1, %eax\n"
    "    ret\n"
    ".seh_endproc\n");

namespace {

bool HasAvx2() {
    static const bool avx2 = __builtin_cpu_supports("avx2");
    return avx2;
}

bool OwnedByGuest(std::uintptr_t address, std::size_t bytes) {
    const auto& arena = Arena::Get();
    return arena.Contains(reinterpret_cast<const void*>(address), bytes) && !arena.OverlapsHostRegion(address, bytes);
}

}

bool GuestArenaCopyOwned_nid_no_patch(std::uintptr_t source, void* destination, std::size_t bytes) {
    return OwnedByGuest(source, bytes) && (HasAvx2() ? GuardedCopyAvx2 : GuardedCopy)(source, destination, bytes) == 0;
}

bool GuestArenaCompareOwned_nid_no_patch(std::uintptr_t source, const void* expected, std::size_t bytes, bool* equal) {
    if (!OwnedByGuest(source, bytes)) return false;
    const auto result = (HasAvx2() ? GuardedCompareAvx2 : GuardedCompare)(source, expected, bytes);
    *equal = result == 0;
    return result >= 0;
}

bool GuestArenaOwned_nid_no_patch(std::uintptr_t source, std::size_t bytes) {
    return OwnedByGuest(source, bytes);
}

bool GuestArenaDigestGuarded_nid_no_patch(std::uintptr_t source, std::uint64_t* lanes, std::size_t bytes) {
    if (bytes == 0) return true;
    return lanes != nullptr && bytes % 32 == 0 && bytes <= std::numeric_limits<std::uintptr_t>::max() - source && GuardedDigestStripes(source, lanes, bytes) == 0;
}

bool GuestArenaStoreOwned_nid_no_patch(std::uintptr_t destination, const void* source, std::size_t bytes) {
    return OwnedByGuest(destination, bytes) && GuardedStore(destination, source, bytes) == 0;
}

bool GuestArenaRecoverWrite_nid_no_patch(EXCEPTION_POINTERS* exception) {
    const auto* record = exception->ExceptionRecord;
    const auto code = record->ExceptionCode;
    if ((code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_IN_PAGE_ERROR) || record->NumberParameters < 2 || record->ExceptionInformation[0] != 1) return false;
    auto* context = exception->ContextRecord;
    const auto at = reinterpret_cast<const char*>(context->Rip);
    if (at != GuardedStoreWideStore && at != GuardedStoreByteStore) return false;
    const auto address = static_cast<std::uintptr_t>(record->ExceptionInformation[1]);
    if (address < context->Rcx || address >= context->R9) return false;
    context->Rip = reinterpret_cast<DWORD64>(GuardedWriteFailed);
    return true;
}

bool GuestArenaRecoverRead_nid_no_patch(EXCEPTION_POINTERS* exception) {
    const auto* record = exception->ExceptionRecord;
    const auto code = record->ExceptionCode;
    if ((code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_IN_PAGE_ERROR) || record->NumberParameters < 2 || record->ExceptionInformation[0] != 0) return false;
    auto* context = exception->ContextRecord;
    const auto at = reinterpret_cast<const char*>(context->Rip);
    const bool avx2 = at == GuardedCopyAvx2Load || at == GuardedCopyAvx2HighLoad || at == GuardedCompareAvx2Load || at == GuardedCompareAvx2HighLoad;
    const auto rip = reinterpret_cast<std::uintptr_t>(at);
    const bool digest = rip >= reinterpret_cast<std::uintptr_t>(GuardedDigestLoads) && rip < reinterpret_cast<std::uintptr_t>(GuardedDigestLoadsEnd);
    if (!avx2 && !digest && at != GuardedCopyWideLoad && at != GuardedCopyByteLoad && at != GuardedCompareWideLoad && at != GuardedCompareByteLoad) return false;
    const auto address = static_cast<std::uintptr_t>(record->ExceptionInformation[1]);
    if (address < context->Rcx || address >= context->R9) return false;
    context->Rip = reinterpret_cast<DWORD64>(avx2 ? GuardedReadFailedAvx2 : GuardedReadFailed);
    return true;
}

void GuestArenaSetProtection_nid_postfix(std::uintptr_t address, std::size_t bytes, std::uint32_t protection) {
    WindowsMappings::Get().SetProtection(address, bytes, protection);
    const auto& arena = Arena::Get();
    const auto arenaEnd = arena.Base() + arena.Size();
    const auto requestEnd = bytes > std::numeric_limits<std::uintptr_t>::max() - address ? std::numeric_limits<std::uintptr_t>::max() : address + bytes;
    const auto begin = arena.Available() ? std::max(address, arena.Base()) : requestEnd;
    const auto end = arena.Available() ? std::min(requestEnd, arenaEnd) : requestEnd;
    for (auto cursor = begin; cursor < end;) {
        MEMORY_BASIC_INFORMATION memory{};
        if (VirtualQuery(reinterpret_cast<const void*>(cursor), &memory, sizeof(memory)) != sizeof(memory))
            throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "guest arena protection query failed");
        const auto stop = std::min(end, reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize);
        DWORD previous = 0;
        if (memory.State == MEM_COMMIT && memory.Type == MEM_PRIVATE && !VirtualProtect(reinterpret_cast<void*>(cursor), stop - cursor, protection, &previous))
            throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "guest arena protection failed");
        cursor = stop;
    }
    noteAccess(reinterpret_cast<const void*>(address), bytes);
}

bool GuestArenaHandleWrite_nid_postfix(std::uintptr_t address) {
    return WindowsMappings::Get().HandleWrite(address);
}

bool GuestArenaHandleRead_nid_postfix(std::uintptr_t address) {
    return WindowsMappings::Get().HandleRead(address);
}

void GuestArenaPinWritable_nid_postfix(const void* pointer, std::size_t bytes) {
    if (!Arena::Get().Contains(pointer, bytes)) return;
    WindowsMappings::Get().Pin(reinterpret_cast<std::uintptr_t>(pointer), bytes);
}

void GuestArenaUnpinWritable_nid_postfix(const void* pointer, std::size_t bytes) {
    if (!Arena::Get().Contains(pointer, bytes)) return;
    WindowsMappings::Get().Unpin(reinterpret_cast<std::uintptr_t>(pointer), bytes);
}

bool GuestArenaProtection_nid_postfix(std::uintptr_t address, std::uint32_t* protection) {
    return WindowsMappings::Get().Protection(address, protection);
}

bool GuestArenaCollectWrites_nid_postfix(std::uintptr_t address, std::size_t bytes, void** pages, std::size_t* count, bool clear) {
    return WindowsMappings::Get().Collect(address, bytes, pages, count, clear);
}

bool GuestArenaCollectArmedWrites_nid_postfix(std::uintptr_t address, std::size_t bytes, void** pages, std::size_t* count, bool clear) {
    return WindowsMappings::Get().Collect(address, bytes, pages, count, clear, WindowsMappings::Collection::Armed);
}

bool GuestArenaCollectFreshWrites_nid_postfix(std::uintptr_t address, std::size_t bytes, void** pages, std::size_t* count, bool clear) {
    return WindowsMappings::Get().Collect(address, bytes, pages, count, clear, WindowsMappings::Collection::Fresh);
}

bool GuestArenaHostRegionOverlaps_nid_postfix(std::uintptr_t address, std::size_t bytes) {
    return Arena::Get().OverlapsHostRegion(address, bytes);
}

std::size_t GuestArenaHostRegions_nid_no_patch(std::uintptr_t* regions, std::size_t capacity) {
    const auto& list = Arena::Get().HostRegions();
    for (std::size_t index = 0; index < list.size() && index < capacity; ++index) {
        regions[2 * index] = list[index].first;
        regions[2 * index + 1] = list[index].second;
    }
    return list.size();
}

bool GuestArenaHostRegionIndexActive_nid_no_patch() {
    return Arena::Get().HostRegionIndexActive();
}

std::uint64_t GuestArenaCommitGeneration_nid_postfix() {
    return commitGeneration.load(std::memory_order_acquire);
}

void GuestArenaSetPrivateMappingObserver_nid_postfix(void (*callback)(std::uintptr_t, std::size_t, std::uint64_t)) {
    privateMappingObserver.store(callback, std::memory_order_release);
}

namespace {

std::pair<std::uintptr_t, std::uintptr_t> WithResidentRuns(std::uintptr_t begin, std::size_t bytes) {
    auto end = begin + bytes;
    std::uintptr_t start = 0;
    std::uintptr_t stop = 0;
    if (WindowsMappings::Get().ResidentSpan(begin, bytes, &start, &stop)) {
        begin = std::min(begin, start);
        end = std::max(end, stop);
    }
    return {begin, end};
}

void ForgetTrapsOverResidentRuns(std::uintptr_t address, std::size_t bytes) {
    const auto [begin, end] = WithResidentRuns(address, bytes);
    static_cast<void>(GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(reinterpret_cast<const void*>(begin), static_cast<std::size_t>(end - begin)));
}

class TrapFence {
public:
    TrapFence(const void* pointer, std::size_t bytes) {
        const auto [begin, end] = WithResidentRuns(reinterpret_cast<std::uintptr_t>(pointer), bytes);
        _pointer = reinterpret_cast<const void*>(begin);
        _bytes = static_cast<std::size_t>(end - begin);
        GuestWriteWatch::GuestWriteWatchBeginHostWrite_nid_postfix(_pointer, _bytes);
    }

    ~TrapFence() {
        GuestWriteWatch::GuestWriteWatchEndHostWrite_nid_postfix(_pointer, _bytes);
    }

    TrapFence(const TrapFence&) = delete;
    TrapFence& operator=(const TrapFence&) = delete;

private:
    const void* _pointer = nullptr;
    std::size_t _bytes = 0;
};

}

void GuestArenaCommit_nid_postfix(void* pointer, std::size_t bytes, std::uint32_t protection, std::size_t granule) {
    if (!Arena::Get().Contains(pointer, bytes)) throw OutsideArena("commit", pointer, bytes);
    const TrapFence fence(pointer, bytes);
    const auto generation = commitGeneration.fetch_add(1, std::memory_order_acq_rel) + 1;
    const auto created = WindowsMappings::Get().Commit(pointer, bytes, protection, granule, Arena::Get().WriteWatched());
    if (const auto callback = privateMappingObserver.load(std::memory_order_acquire)) {
        for (const auto& [address, size] : created) callback(address, size, generation);
    }
    noteAccess(pointer, bytes);
}

void GuestArenaReset_nid_postfix(void* pointer, std::size_t bytes) {
    if (!Arena::Get().Contains(pointer, bytes)) throw OutsideArena("reset", pointer, bytes);
    const TrapFence fence(pointer, bytes);
    WindowsMappings::Get().Reset(pointer, bytes);
}

void GuestArenaMap_nid_postfix(void* pointer, std::size_t bytes, void* section, std::uint64_t offset, std::uint32_t protection) {
    if (!Arena::Get().Contains(pointer, bytes)) throw OutsideArena("shared mapping", pointer, bytes);
    const TrapFence fence(pointer, bytes);
    WindowsMappings::Get().Map(pointer, bytes, section, offset, protection, Arena::Get().WriteWatched(), false);
    noteAccess(pointer, bytes);
}

void GuestArenaMapZero_nid_postfix(void* pointer, std::size_t bytes) {
    if (!Arena::Get().Contains(pointer, bytes)) throw OutsideArena("zero page mapping", pointer, bytes);
    const TrapFence fence(pointer, bytes);
    const auto generation = commitGeneration.fetch_add(1, std::memory_order_acq_rel) + 1;
    WindowsMappings::Get().MapZero(pointer, bytes);
    if (const auto callback = privateMappingObserver.load(std::memory_order_acquire)) callback(reinterpret_cast<std::uintptr_t>(pointer), bytes, generation);
    noteAccess(pointer, bytes);
}

void GuestArenaMapDirect_nid_postfix(void* pointer, std::size_t bytes, void* section, std::uint64_t offset, std::uint32_t protection) {
    if (!Arena::Get().Contains(pointer, bytes)) throw OutsideArena("direct memory mapping", pointer, bytes);
    const TrapFence fence(pointer, bytes);
    const auto generation = commitGeneration.fetch_add(1, std::memory_order_acq_rel) + 1;
    std::vector<std::pair<std::uintptr_t, std::size_t>> created;
    std::exception_ptr failure;
    try {
        WindowsMappings::Get().Map(pointer, bytes, section, offset, protection, Arena::Get().WriteWatched(), true, PAGE_EXECUTE_READWRITE, SIZE_MAX, &created);
    } catch (...) {
        failure = std::current_exception();
    }
    try {
        if (const auto callback = privateMappingObserver.load(std::memory_order_acquire)) {
            for (const auto& [address, size] : created) callback(address, size, generation);
        }
    } catch (...) {
        if (failure != nullptr) std::rethrow_exception(failure);
        throw;
    }
    if (failure != nullptr) std::rethrow_exception(failure);
    noteAccess(pointer, bytes);
}

void GuestArenaMapFile_nid_postfix(void* pointer, std::size_t bytes, void* section, std::uint64_t offset, std::uint32_t protection, std::uint32_t viewProtection, std::size_t sectionBytes) {
    if (!Arena::Get().Contains(pointer, bytes)) throw OutsideArena("file mapping", pointer, bytes);
    const TrapFence fence(pointer, bytes);
    WindowsMappings::Get().Map(pointer, bytes, section, offset, protection, Arena::Get().WriteWatched(), false, viewProtection, sectionBytes);
}

void* GuestArenaMapAlias_nid_postfix(std::uintptr_t address, std::size_t bytes) {
    ForgetTrapsOverResidentRuns(address, bytes);
    return WindowsMappings::Get().MapAlias(address, bytes);
}

void* GuestArenaMapAliasForImport_nid_no_patch(std::uintptr_t address, std::size_t bytes, bool* boundsRefused) {
    ForgetTrapsOverResidentRuns(address, bytes);
    return WindowsMappings::Get().MapAlias(address, bytes, boundsRefused);
}

void GuestArenaUnmapAlias_nid_postfix(void* alias) {
    WindowsMappings::Get().UnmapAlias(alias);
}

bool GuestArenaResidentSpan_nid_postfix(std::uintptr_t address, std::size_t bytes, std::uintptr_t* start, std::uintptr_t* end) {
    return WindowsMappings::Get().ResidentSpan(address, bytes, start, end);
}

void GuestArenaCompareWhenShared_nid_no_patch(std::uintptr_t address, std::size_t bytes) {
    WindowsMappings::Get().CompareWhenShared(address, bytes);
}

void GuestArenaCompareResidentWhenShared_nid_no_patch(std::uintptr_t address, std::size_t bytes) {
    WindowsMappings::Get().CompareWhenShared(address, bytes, true);
}

void GuestArenaComparedPages_nid_no_patch(std::uintptr_t address, std::size_t bytes, void** pages, std::size_t* count) {
    WindowsMappings::Get().ComparedPages(address, bytes, pages, count, false);
}

void GuestArenaTakeUnreportedPages_nid_no_patch(std::uintptr_t address, std::size_t bytes, void** pages, std::size_t* count) {
    WindowsMappings::Get().ComparedPages(address, bytes, pages, count, true);
}

void GuestArenaKnownZero_nid_no_patch(std::uintptr_t address, std::size_t bytes, void (*zero)(void* context, std::uintptr_t begin, std::uintptr_t end), void* context) {
    WindowsMappings::Get().KnownZero(address, bytes, zero, context);
}

void GuestArenaForgetKnownZero_nid_no_patch(std::uintptr_t address, std::size_t bytes) {
    WindowsMappings::Get().ForgetKnownZero(address, bytes);
}

std::uint64_t GuestArenaKnownZeroMarks_nid_no_patch() {
    return WindowsMappings::Get().KnownZeroMarks();
}

void GuestArenaForgetSection_nid_postfix(void* section) {
    WindowsMappings::Get().ForgetSection(section);
}

bool GuestArenaForgetReusableSection_nid_no_patch(void* section) {
    return WindowsMappings::Get().ForgetSection(section);
}
#endif

#if defined(__linux__) || defined(__APPLE__)
namespace {
int PosixProtection(std::uint32_t windowsProtection) {
    switch (windowsProtection) {
    case 0x01: return PROT_NONE;
    case 0x02: return PROT_READ;
    case 0x04: return PROT_READ | PROT_WRITE;
    case 0x08: return PROT_READ | PROT_WRITE;
    case 0x10: return PROT_EXEC;
    case 0x20: return PROT_READ | PROT_EXEC;
    case 0x40: return PROT_READ | PROT_WRITE | PROT_EXEC;
    default: throw std::runtime_error("guest arena: unmapped protection value");
    }
}

void* PlaceAt(void* pointer, std::size_t bytes, std::uint32_t protection) {
    return mmap(pointer, bytes, PosixProtection(protection), MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
}
}
#endif

#if defined(__linux__) || defined(__APPLE__)
void GuestArenaSetProtection_nid_postfix(std::uintptr_t address, std::size_t bytes, std::uint32_t protection) {
    if (!Arena::Get().Contains(reinterpret_cast<void*>(address), bytes)) throw OutsideArena("set protection", reinterpret_cast<void*>(address), bytes);
#if defined(__APPLE__) || defined(__linux__)
    if (const int error = GuestWriteWatch::GuestWriteWatchProtect_nid_postfix(reinterpret_cast<void*>(address), bytes, PosixProtection(protection)); error != 0)
        throw std::system_error(error, std::generic_category(), "guest arena protection failed");
#else
    if (mprotect(reinterpret_cast<void*>(address), bytes, PosixProtection(protection)) != 0)
        throw std::system_error(errno, std::generic_category(), "guest arena protection failed");
#endif
    noteAccess(reinterpret_cast<const void*>(address), bytes);
}

void GuestArenaCommit_nid_postfix(void* pointer, std::size_t bytes, std::uint32_t protection, std::size_t granule) {
    (void)granule;
    if (!Arena::Get().Contains(pointer, bytes)) throw OutsideArena("commit", pointer, bytes);
    const bool marked = Arena::Get().MarkUsedForCommit(pointer, bytes);
    try {
        if (PlaceAt(pointer, bytes, protection) == MAP_FAILED) throw std::system_error(errno, std::generic_category(), "guest arena commit failed");
    } catch (...) {
        if (marked) Arena::Get().Release(pointer, bytes);
        throw;
    }
    noteAccess(pointer, bytes);
}

void GuestArenaReset_nid_postfix(void* pointer, std::size_t bytes) {
    if (!Arena::Get().Contains(pointer, bytes)) throw OutsideArena("reset", pointer, bytes);
    if (PlaceAt(pointer, bytes, 0x01) == MAP_FAILED) throw std::system_error(errno, std::generic_category(), "guest arena reset failed");
}
#elif defined(__EMSCRIPTEN__)
void GuestArenaSetProtection_nid_postfix(std::uintptr_t address, std::size_t bytes, std::uint32_t protection) {
    static_cast<void>(protection);
    if (!Arena::Get().Contains(reinterpret_cast<void*>(address), bytes)) throw OutsideArena("set protection", reinterpret_cast<void*>(address), bytes);
}

void GuestArenaCommit_nid_postfix(void* pointer, std::size_t bytes, std::uint32_t protection, std::size_t granule) {
    static_cast<void>(protection);
    static_cast<void>(granule);
    if (!Arena::Get().Contains(pointer, bytes)) throw OutsideArena("commit", pointer, bytes);
    Arena::Get().MarkUsedForCommit(pointer, bytes);
    Arena::Get().ZeroDirty(pointer, bytes);
}

void GuestArenaReset_nid_postfix(void* pointer, std::size_t bytes) {
    if (!Arena::Get().Contains(pointer, bytes)) throw OutsideArena("reset", pointer, bytes);
    Arena::Get().NoteDirty(pointer, bytes);
}
#endif

bool GuestArenaArmOwned_nid_no_patch(std::uintptr_t address, std::size_t bytes, std::uint64_t* words, std::size_t count, unsigned flags) {
#ifdef _WIN32
    if (bytes == 0 || bytes > std::numeric_limits<std::uintptr_t>::max() - address) return false;
    const auto first = address & ~std::uintptr_t{65535};
    const auto last = (address + bytes - 1) | std::uintptr_t{65535};
    if (last == std::numeric_limits<std::uintptr_t>::max() || !Arena::Get().InUserWindow(reinterpret_cast<void*>(first), last + 1 - first) || Arena::Get().OverlapsHostRegion(first, last + 1 - first)) return false;
    return WindowsMappings::Get().ArmOwned(address, bytes, words, count, flags);
#else
    static_cast<void>(address);
    static_cast<void>(bytes);
    static_cast<void>(words);
    static_cast<void>(count);
    static_cast<void>(flags);
    return false;
#endif
}

bool GuestArenaOwnedUnchanged_nid_no_patch(std::uintptr_t address, std::size_t bytes, const std::uint64_t* words, std::size_t count) {
#ifdef _WIN32
    return WindowsMappings::Get().OwnedUnchanged(address, bytes, words, count);
#else
    static_cast<void>(address);
    static_cast<void>(bytes);
    static_cast<void>(words);
    static_cast<void>(count);
    return false;
#endif
}

bool GuestArenaWriteWatched_nid_postfix() {
    return Arena::Get().WriteWatched();
}

void GuestArenaSetHostWriteHook_nid_no_patch(void (*hook)(std::uintptr_t, std::size_t)) {
    hostWriteHook.store(hook, std::memory_order_release);
}

void GuestArenaSetAccessObserver_nid_postfix(void (*callback)(std::uintptr_t address, std::size_t bytes)) {
    accessObserver.store(callback, std::memory_order_release);
}

void GuestArenaSetHostReadHook_nid_no_patch(void (*hook)(std::uintptr_t, std::size_t)) {
    hostReadHook.store(hook, std::memory_order_release);
}

void GuestArenaPrepareHostRead_nid_no_patch(const void* pointer, std::size_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    if (address == 0 || bytes == 0 || bytes > std::numeric_limits<std::uintptr_t>::max() - address) return;
    if (const auto hook = hostReadHook.load(std::memory_order_acquire)) hook(address, bytes);
}

bool GuestArenaAliasRanges_nid_no_patch(std::uintptr_t address, std::size_t bytes, std::uintptr_t* ranges, std::size_t capacity, std::size_t* count, std::uint64_t* stamp) {
    *count = 0;
    if (stamp != nullptr) *stamp = 0;
    if (bytes > std::numeric_limits<std::uintptr_t>::max() - address) return false;
#ifdef _WIN32
    return WindowsMappings::Get().AliasRanges(address, bytes, ranges, capacity, count, stamp);
#else
    static_cast<void>(ranges);
    static_cast<void>(capacity);
    return false;
#endif
}

std::uint64_t GuestArenaAliasSerial_nid_no_patch() {
#ifdef _WIN32
    return WindowsMappings::Get().AliasSerial();
#else
    return 0;
#endif
}
bool GuestArenaBeginHostWrite_nid_postfix(void* pointer, std::size_t bytes) {
    if (const auto hook = hostWriteHook.load(std::memory_order_acquire); hook != nullptr && bytes != 0) hook(reinterpret_cast<std::uintptr_t>(pointer), bytes);
#ifdef __APPLE__
    const auto first = reinterpret_cast<std::uintptr_t>(pointer);
    if (bytes != 0 && bytes <= UINTPTR_MAX - first) {
        for (auto cursor = first; cursor < first + bytes;) {
            std::uintptr_t runEnd = first + bytes;
            const int protection = GuestWriteWatch::GuestWriteWatchProtection_nid_postfix(cursor, first + bytes, &runEnd);
            if (protection >= 0 && (protection & PROT_WRITE) == 0) return false;
            cursor = runEnd;
        }
    }
#endif
    GuestWriteWatch::GuestWriteWatchBeginHostWrite_nid_postfix(pointer, bytes);
#ifdef _WIN32
    if (WindowsMappings::Get().BeginHostWrite(reinterpret_cast<std::uintptr_t>(pointer), bytes)) return true;
    GuestWriteWatch::GuestWriteWatchEndHostWrite_nid_postfix(pointer, bytes);
    return false;
#else
    return true;
#endif
}

bool GuestArenaTryBeginHostWrite_nid_no_patch(void* pointer, std::size_t bytes) {
#if defined(__APPLE__)
    if (const auto hook = hostWriteHook.load(std::memory_order_acquire); hook != nullptr && bytes != 0) hook(reinterpret_cast<std::uintptr_t>(pointer), bytes);
    return GuestWriteWatch::GuestWriteWatchTryBeginHostWrite_nid_postfix(pointer, bytes);
#else
    return GuestArenaBeginHostWrite_nid_postfix(pointer, bytes);
#endif
}

#ifdef _WIN32
bool GuestArenaBeginHostImport_nid_no_patch(void* pointer, std::size_t bytes) {
    return WindowsMappings::Get().BeginHostWrite(reinterpret_cast<std::uintptr_t>(pointer), bytes, false);
}

void GuestArenaEndHostImport_nid_no_patch(void* pointer, std::size_t bytes) {
    WindowsMappings::Get().EndHostWrite(reinterpret_cast<std::uintptr_t>(pointer), bytes, false);
}
#endif

void GuestArenaEndHostWrite_nid_postfix(void* pointer, std::size_t bytes) {
#ifdef _WIN32
    WindowsMappings::Get().EndHostWrite(reinterpret_cast<std::uintptr_t>(pointer), bytes);
#endif
    GuestWriteWatch::GuestWriteWatchEndHostWrite_nid_postfix(pointer, bytes);
}

#ifndef _WIN32
namespace {

std::atomic<SharedBackingResolver> sharedBackingResolver{nullptr};
std::atomic<SharedBackingWriter> sharedBackingWriter{nullptr};
std::atomic<SharedBackingRunsResolver> sharedBackingRunsResolver{nullptr};
std::atomic<SharedBackingHostFallback> sharedBackingHostFallback{nullptr};

}

void GuestArenaSetSharedBacking_nid_postfix(SharedBackingResolver resolver) {
    sharedBackingResolver.store(resolver, std::memory_order_release);
}

void GuestArenaSetSharedBackingWriter_nid_no_patch(SharedBackingWriter writer) {
    sharedBackingWriter.store(writer, std::memory_order_release);
}

bool GuestArenaWriteSharedBacking_nid_no_patch(std::uintptr_t address, const void* source, std::size_t bytes) {
    const auto writer = sharedBackingWriter.load(std::memory_order_acquire);
    return writer != nullptr && writer(address, source, bytes);
}

bool GuestArenaSharedBacking_nid_postfix(std::uintptr_t address, std::size_t bytes, int* file, std::uint64_t* offset) {
    const auto resolver = sharedBackingResolver.load(std::memory_order_acquire);
    return resolver != nullptr && resolver(address, bytes, file, offset);
}

void GuestArenaSetSharedBackingRuns_nid_postfix(SharedBackingRunsResolver resolver) {
    sharedBackingRunsResolver.store(resolver, std::memory_order_release);
}

bool GuestArenaSharedBackingRuns_nid_postfix(std::uintptr_t address, std::size_t bytes, int* file, SharedBackingRun* runs, std::size_t capacity, std::size_t* count) {
    const auto resolver = sharedBackingRunsResolver.load(std::memory_order_acquire);
    return resolver != nullptr && resolver(address, bytes, file, runs, capacity, count);
}

void GuestArenaSetSharedBackingHostFallback_nid_no_patch(SharedBackingHostFallback fallback) {
    sharedBackingHostFallback.store(fallback, std::memory_order_release);
}

bool GuestArenaSharedBackingHostFallback_nid_no_patch(std::uintptr_t address, std::size_t bytes) {
    const auto fallback = sharedBackingHostFallback.load(std::memory_order_acquire);
    return fallback != nullptr && fallback(address, bytes);
}

bool GuestArenaOverlapsHostRegion_nid_no_patch(std::uintptr_t address, std::size_t bytes) {
    return Arena::Get().OverlapsHostRegion(address, bytes);
}

void GuestArenaReleaseHostRegion_nid_no_patch(const void* pointer, std::size_t bytes) {
    Arena::Get().ReleaseHostRegion(pointer, bytes);
}
#endif

}
