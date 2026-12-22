#include "prx/libkernel/DirectMemory/DirectMemory.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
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
        FormatDirectMemorySizeReport(line, sizeof(line), parts, 0x26353c000ull, 8 * GiB, 4 * GiB);
        std::puts(line);
        Check(std::strstr(line, "reporting 4096 MiB") && std::strstr(line, "limiting physical memory / 2") && std::strstr(line, "physical memory 8192 MiB, / 2 = 4096 MiB"), "size report names the physical limit");
        parts = DirectMemoryBudgetLimits(13824 * MiB, 512 * MiB, 0x26353c000ull, 16 * GiB);
        FormatDirectMemorySizeReport(line, sizeof(line), parts, 0x26353c000ull, 16 * GiB, 512 * MiB);
        std::puts(line);
        Check(std::strstr(line, "limiting APS5_DIRECT_MEMORY_CAP") && std::strstr(line, "APS5_DIRECT_MEMORY_CAP 512 MiB"), "size report names the env cap");
        parts = DirectMemoryBudgetLimits(13824 * MiB, 0, 0, 8 * GiB);
        FormatDirectMemorySizeReport(line, sizeof(line), parts, 0, 8 * GiB, 4096 * MiB);
        Check(std::strstr(line, "limiting physical memory / 2"), "a zero arena is not reported as a limit");
        parts = DirectMemoryBudgetLimits(13824 * MiB, 0, 0x26353c000ull, 0);
        FormatDirectMemorySizeReport(line, sizeof(line), parts, 0x26353c000ull, 0, ClampDirectMemoryBudget(13824 * MiB, 0x26353c000ull, 0));
        std::puts(line);
        Check(std::strstr(line, "limiting arena x 3/4") && std::strstr(line, "reporting 7335 MiB"), "size report names the arena limit (0x1ca7e0000 = 7335 MiB)");
    }
    const std::size_t n = FormatDirectMemoryCallReport(line, sizeof(line), "sceKernelAllocateDirectMemory", 0x1f400000, 0, 10);
    std::puts(line);
    Check(n == std::strlen(line) && std::strstr(line, "sceKernelAllocateDirectMemory bytes 524288000 (bucket 2^28) result 0 (occurrence 10)"), "call report format");
    Check(FormatDirectMemoryCallReport(line, 8, "x", 1, 0, 1) == 7 && line[7] == '\0', "call report truncates safely");
    std::printf(fails ? "direct-memory report harness: %d FAILED\n" : "direct-memory report harness: all checks passed\n", fails);
    return fails != 0;
}
