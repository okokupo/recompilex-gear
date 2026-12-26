#include "prx/libkernel/UeAllocator/Diagnostics.hpp"

#include <atomic>
#include <cstdio>
#include <cstdlib>

namespace {

constexpr unsigned DirectMemoryRecordLimit = 16;
std::atomic<unsigned> directMemoryRecords{0};
// 0 = no layout installed yet, 1 = Unreal Engine 5, -1 = another layout.
std::atomic<int> installedUnrealEngine5{0};

bool DirectMemoryRecordsWanted() {
    static const bool wanted = std::getenv("APS5_DIRECT_MEMORY_MAP_LOG") != nullptr;
    return wanted;
}

}

void UeReportInstalled(std::string_view layoutName, std::uint32_t getter, std::uint32_t slots, const void* object, const void* vtable) {
    installedUnrealEngine5.store(layoutName.starts_with("Unreal Engine 5") ? 1 : -1);
    std::fprintf(stderr, "rx: ue allocator: installed layout=\"%.*s\" getter=%u slots=%u object=%p vtable=%p\n", static_cast<int>(layoutName.size()),
        layoutName.data(), getter, slots, object, vtable);
}

void UeReportDirectMemory(const char* name, std::uint64_t address, std::size_t bytes, std::int64_t result) {
    if (!DirectMemoryRecordsWanted()) return;
    const unsigned record = directMemoryRecords.fetch_add(1, std::memory_order_relaxed) + 1;
    if (record > DirectMemoryRecordLimit) return;
    std::fprintf(stderr, "rx: direct memory: %s address 0x%llx bytes %zu result %lld (record %u of %u)\n", name != nullptr ? name : "?",
        static_cast<unsigned long long>(address), bytes, static_cast<long long>(result), record, DirectMemoryRecordLimit);
}

bool UeInstalledUnrealEngine5() {
    return installedUnrealEngine5.load() == 1;
}
