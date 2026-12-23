#include "prx/libkernel/DirectMemory/DirectMemory.hpp"
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cstring>
#include <iterator>
#include <utility>
static int fails = 0;
static void Check(bool ok, const char* what) { if (!ok) { std::printf("FAIL %s\n", what); ++fails; } }
int main() {
    constexpr std::size_t GiB = 1024ull * 1024 * 1024, MiB = 1024ull * 1024;
    Check(ClampDirectMemoryBudget(13824 * MiB, 0, 0) == 13824 * MiB, "clamp keeps the request without limits");
    Check(ClampDirectMemoryBudget(13824 * MiB, 0x26353c000ull, 8 * GiB) == 4 * GiB, "SLR arena, 8 GiB device -> 4 GiB");
    Check(DirectMemorySizeBucket(0) == 0 && DirectMemorySizeBucket(1) == 0 && DirectMemorySizeBucket(2) == 1 && DirectMemorySizeBucket(3) == 1 && DirectMemorySizeBucket(0x1f400000) == 28 && DirectMemorySizeBucket(0x20000000) == 29 && DirectMemorySizeBucket(0x3fffffff) == 29, "size buckets are floor(log2)");
    Check(ReportDirectMemoryOccurrence(1) && ReportDirectMemoryOccurrence(10) && ReportDirectMemoryOccurrence(100) && ReportDirectMemoryOccurrence(1000) && ReportDirectMemoryOccurrence(10000) && ReportDirectMemoryOccurrence(250000), "report at 1/10/100/1000 and every 10000");
    Check(!ReportDirectMemoryOccurrence(2) && !ReportDirectMemoryOccurrence(9999) && !ReportDirectMemoryOccurrence(10001) && !ReportDirectMemoryOccurrence(0), "stay silent otherwise");
    char line[512];
    {   auto parts = DirectMemoryBudgetLimits(13824 * MiB, 0, 0x26353c000ull, 8 * GiB);
        FormatDirectMemorySizeReport(line, sizeof(line), parts, 0x26353c000ull, 8 * GiB, 4 * GiB, nullptr);
        std::puts(line);
        Check(std::strstr(line, "reporting 4096 MiB") && std::strstr(line, "limiting physical memory / 2") && std::strstr(line, "physical memory 8192 MiB, / 2 = 4096 MiB"), "size report names the physical limit");
        parts = DirectMemoryBudgetLimits(13824 * MiB, 512 * MiB, 0x26353c000ull, 16 * GiB);
        FormatDirectMemorySizeReport(line, sizeof(line), parts, 0x26353c000ull, 16 * GiB, 512 * MiB, nullptr);
        std::puts(line);
        Check(std::strstr(line, "limiting APS5_DIRECT_MEMORY_CAP") && std::strstr(line, "APS5_DIRECT_MEMORY_CAP 512 MiB"), "size report names the env cap");
        parts = DirectMemoryBudgetLimits(13824 * MiB, 0, 0, 8 * GiB);
        FormatDirectMemorySizeReport(line, sizeof(line), parts, 0, 8 * GiB, 4096 * MiB, nullptr);
        Check(std::strstr(line, "limiting physical memory / 2"), "a zero arena is not reported as a limit");
        parts = DirectMemoryBudgetLimits(13824 * MiB, 0, 0x26353c000ull, 0);
        FormatDirectMemorySizeReport(line, sizeof(line), parts, 0x26353c000ull, 0, ClampDirectMemoryBudget(13824 * MiB, 0x26353c000ull, 0), nullptr);
        std::puts(line);
        Check(std::strstr(line, "limiting arena x 3/4") && std::strstr(line, "reporting 7335 MiB"), "size report names the arena limit (0x1ca7e0000 = 7335 MiB)");
    }
    const std::size_t n = FormatDirectMemoryCallReport(line, sizeof(line), "sceKernelAllocateDirectMemory", 0x1f400000, 0, 10);
    std::puts(line);
    Check(n == std::strlen(line) && std::strstr(line, "sceKernelAllocateDirectMemory bytes 524288000 (bucket 2^28) result 0 (occurrence 10)"), "call report format");
    Check(FormatDirectMemoryCallReport(line, 8, "x", 1, 0, 1) == 7 && line[7] == '\0', "call report truncates safely");
    Check(IsLegacyDirectMemoryTitle("PPSA09141", "PPSA09141"), "the listed title is legacy");
    Check(IsLegacyDirectMemoryTitle("PPSA09141", "PPSA23372,PPSA09141"), "a later entry in the list matches");
    Check(IsLegacyDirectMemoryTitle("PPSA09141", "PPSA09141,PPSA23372"), "an earlier entry in the list matches");
    Check(!IsLegacyDirectMemoryTitle("PPSA23372", "PPSA09141") && !IsLegacyDirectMemoryTitle("PPSA091410", "PPSA09141") && !IsLegacyDirectMemoryTitle("PPSA0914", "PPSA09141") && !IsLegacyDirectMemoryTitle("XPPSA09141", "PPSA09141") && !IsLegacyDirectMemoryTitle(nullptr, "PPSA09141") && !IsLegacyDirectMemoryTitle("PPSA09141", nullptr) && !IsLegacyDirectMemoryTitle("PPSA09141", ""), "only an exact listed id is legacy");
    Check(IsLegacyDirectMemoryTitle("PPSA09141", ",PPSA09141") && IsLegacyDirectMemoryTitle("PPSA09141", "PPSA09141,,"), "empty entries in the list are skipped");
    {   const auto parts = DirectMemoryBudgetLimits(13824 * MiB, 0, 0x26353c000ull, 8 * GiB);
        Check(ReportedDirectMemoryBudget(parts, true) == 13824 * MiB, "legacy title on an 8 GiB device keeps 13824 MiB");
        Check(ReportedDirectMemoryBudget(parts, false) == 4 * GiB, "any other title on the same device reports 4 GiB");
        const auto capped = DirectMemoryBudgetLimits(13824 * MiB, 512 * MiB, 0x26353c000ull, 8 * GiB);
        Check(ReportedDirectMemoryBudget(capped, true) == 512 * MiB, "legacy title with APS5_DIRECT_MEMORY_CAP=512 reports 512 MiB");
        Check(ReportedDirectMemoryBudget(capped, false) == 512 * MiB, "the cap also applies to other titles");
        FormatDirectMemorySizeReport(line, sizeof(line), parts, 0x26353c000ull, 8 * GiB, ReportedDirectMemoryBudget(parts, true), "PPSA09141");
        Check(std::strstr(line, "reporting 13824 MiB") && std::strstr(line, "limiting legacy-report-PPSA09141"), "legacy title is labelled in the size report");
        FormatDirectMemorySizeReport(line, sizeof(line), capped, 0x26353c000ull, 8 * GiB, ReportedDirectMemoryBudget(capped, true), "PPSA09141");
        Check(std::strstr(line, "reporting 512 MiB") && std::strstr(line, "limiting legacy-report-PPSA09141"), "legacy label wins over the cap in the report");
    }
    {   const std::pair<std::uint64_t, std::uint64_t> none[] = {};
        const std::pair<std::uint64_t, std::uint64_t> whole[] = {{0x200000000ull, 0x400000000ull}};
        const std::pair<std::uint64_t, std::uint64_t> touching[] = {{0x200000000ull, 0x280000000ull}, {0x280000000ull, 0x400000000ull}, {0x500000000ull, 0x500100000ull}};
        const std::pair<std::uint64_t, std::uint64_t> apart[] = {{0x200000000ull, 0x280000000ull}, {0x300000000ull, 0x380000000ull}};
        const std::pair<std::uint64_t, std::uint64_t> contained[] = {{0x200000000ull, 0x300000000ull}, {0x380000000ull, 0x400000000ull}};
        const std::pair<std::uint64_t, std::uint64_t> reversed[] = {{0x200000000ull, 0x100000000ull}};
        Check(LargestMergedSpan(none, 0) == 0 && LargestMergedSpan(nullptr, 0) == 0, "no reservation spans nothing");
        Check(LargestMergedSpan(whole, 1) == 8 * GiB, "one 8 GiB reservation");
        Check(LargestMergedSpan(touching, 3) == 8 * GiB, "touching reservations merge into one span");
        Check(LargestMergedSpan(apart, 2) == 2 * GiB, "separate reservations do not merge");
        Check(LargestMergedSpan(contained, 2) == 4 * GiB, "the largest span wins");
        Check(LargestMergedSpan(reversed, 1) == 0, "an empty or inverted range counts for nothing");
        Check(DirectMemoryArenaCapacity(1319 * MiB, 8 * GiB) == 8 * GiB && DirectMemoryArenaCapacity(10 * GiB, 0) == 10 * GiB && DirectMemoryArenaCapacity(0, 0) == 0, "the arena capacity is the larger of free and reserved");
    }
    {   const std::size_t freeAfterReserve = 0x26353c000ull - 8 * GiB;
        const std::size_t physical = 11441 * MiB;
        const auto before = DirectMemoryBudgetLimits(13824 * MiB, 0, freeAfterReserve, physical);
        const auto after = DirectMemoryBudgetLimits(13824 * MiB, 0, DirectMemoryArenaCapacity(freeAfterReserve, 8 * GiB), physical);
        const std::size_t beforeMiB = ReportedDirectMemoryBudget(before, false) / MiB, afterMiB = ReportedDirectMemoryBudget(after, false) / MiB;
        std::printf("free %zu MiB, reserved 8192 MiB, physical %zu MiB: budget %zu MiB -> %zu MiB\n", freeAfterReserve / MiB, physical / MiB, beforeMiB, afterMiB);
        Check(beforeMiB == 1191 && afterMiB == 5720, "a title that reserved 8 GiB first gets the physical half, not three quarters of what is left");
        Check(after.physicalLimit == physical / 2 && after.arenaLimit == 6 * GiB && after.arenaLimit > after.physicalLimit, "the reservation lifts the arena limit above the physical limit");
        const auto untouched = DirectMemoryBudgetLimits(13824 * MiB, 0, DirectMemoryArenaCapacity(10240 * MiB, 0), physical);
        Check(ReportedDirectMemoryBudget(untouched, false) == physical / 2 / 65536 * 65536 && untouched.arenaLimit == 7680 * MiB && ReportedDirectMemoryBudget(untouched, false) / MiB == 5720, "a title without a reservation reports what it did before");
        char line[512];
        const std::size_t used = FormatDirectMemorySizeReport(line, sizeof(line), after, DirectMemoryArenaCapacity(freeAfterReserve, 8 * GiB), physical, ReportedDirectMemoryBudget(after, false), nullptr, freeAfterReserve, 8 * GiB);
        std::puts(line);
        Check(used == std::strlen(line) && line[used - 1] == '\n' && std::count(line, line + used, '\n') == 1, "the size report stays one line");
        Check(std::strstr(line, "reporting 5720 MiB") && std::strstr(line, "arena contiguous 8192 MiB, x 3/4 = 6144 MiB") && std::strstr(line, "arena free 1589 MiB, guest reservation 8192 MiB"), "the size report names the free and reserved arena");
        Check(FormatDirectMemorySizeReport(line, sizeof(line), after, 8 * GiB, physical, 5720 * MiB, nullptr) == std::strlen(line) && !std::strstr(line, "guest reservation"), "no reservation field without a reservation");
    }
    std::printf(fails ? "direct-memory report harness: %d FAILED\n" : "direct-memory report harness: all checks passed\n", fails);
    return fails != 0;
}
