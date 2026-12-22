#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/DirectMemory/DirectMemory.hpp"
#include "SceTypes.hpp"

#include <cstdint>
#include <cstdlib>

static void Require(bool value) {
    if (!value) std::abort();
}

int main() {
    unsetenv("APS5_DIRECT_MEMORY_CAP");
    unsetenv("APS5_DIRECT_MEMORY_FROM_FLEXIBLE");
    const std::size_t size = sceKernelGetDirectMemorySize();
    constexpr std::size_t GiB = 1024ull * 1024 * 1024;
    Require(ClampDirectMemoryBudget(13824ull * 1024 * 1024, 0, 0) == 13824ull * 1024 * 1024);
    Require(ClampDirectMemoryBudget(13824ull * 1024 * 1024, 0x26353c000ull, 0) == 0x26353c000ull - 0x26353c000ull / 4 - ((0x26353c000ull - 0x26353c000ull / 4) % (64u * 1024u)));
    Require(ClampDirectMemoryBudget(13824ull * 1024 * 1024, 16 * GiB, 8 * GiB) == 4 * GiB);
    Require(ClampDirectMemoryBudget(64ull * 1024 * 1024, 16 * GiB, 8 * GiB) == 64ull * 1024 * 1024);
    Require(ClampDirectMemoryBudget(1, 16 * GiB, 8 * GiB) == 0);
    Require(size > 0 && size <= DIRECT_MEMORY_SIZE);
    Require(size % (64u * 1024u) == 0);
    const std::size_t arena = LargestContiguousGuestArena();
    if (arena != 0) Require(size <= arena - arena / 4);
    const std::size_t physical = HostPhysicalMemory();
    if (physical != 0) Require(size <= physical / 2);
    Require(size == DirectMemoryBudget(DIRECT_MEMORY_SIZE));
    Require(DirectMemoryBudget(0) == 0);
    Require(DirectMemoryBudget(1) == 0);
    Require(DirectMemoryBudget(64u * 1024u) == 64u * 1024u || DirectMemoryBudget(64u * 1024u) == 0);
    setenv("APS5_DIRECT_MEMORY_CAP", "64", 1);
    const std::size_t capped = DirectMemoryBudget(DIRECT_MEMORY_SIZE);
    Require(capped <= 64u * 1024u * 1024u);
    unsetenv("APS5_DIRECT_MEMORY_CAP");
    std::int64_t start = -1;
    std::size_t bytes = 0;
    Require(sceKernelAvailableDirectMemorySize(0, 0, 0x10000, &start, &bytes) == 0);
    Require(bytes <= size && start >= 0);
    Require(sceKernelGetDirectMemorySize() == size);
    return 0;
}
