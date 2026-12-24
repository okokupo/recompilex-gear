// Adapted from nxnative commit c7c4b992b1e3de9364725d9d3d93e00f35da1ee8, dm/host/hle_uemalloc.c: the freed rings, the alignment and reallocation rules, the slot entry points and the host vtable.
// The original copyright and licence notice follows unchanged.
// MIT License
//
// Copyright (c) 2026 seedds
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.

#include "prx/libkernel/UeAllocator/UeAllocator.hpp"
#include "prx/libkernel/UeAllocator/Diagnostics.hpp"
#include "prx/libkernel/UeAllocator/include/UeAllocator.hpp"
#include "prx/libc/include/General.hpp"
#if defined(APS5_RX_GUEST)
#include "rx/Bridge.hpp"
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <pthread.h>
#include <vector>

namespace {

IUeAllocatorBackend& Backend() {
    static IUeAllocatorBackend* const backend = UeMakeAllocatorBackend().release();
    return *backend;
}

std::atomic<std::int64_t> usedBytes{0};
std::atomic<std::uint64_t> liveBlocks{0};
std::atomic<std::uint64_t> heldBlocks{0};

void Account(std::int64_t bytes, std::int64_t blocks) noexcept {
    if (bytes != 0) usedBytes.fetch_add(bytes, std::memory_order_relaxed);
    if (blocks != 0) liveBlocks.fetch_add(static_cast<std::uint64_t>(blocks), std::memory_order_relaxed);
}

void ReleaseHeld(void* pointer) {
    Backend().Release(pointer);
    heldBlocks.fetch_sub(1, std::memory_order_relaxed);
}

[[noreturn]] void OutOfMemory(const char* what, std::size_t size, std::size_t alignment) {
    std::fprintf(stderr, "rx: ue allocator: out of memory in %s (%zu bytes, alignment %zu, %llu bytes in use)\n", what, size, alignment,
        static_cast<unsigned long long>(usedBytes.load(std::memory_order_relaxed)));
    std::abort();
}

void Release(void* pointer);

constexpr std::size_t FreedClasses = 12;
constexpr std::size_t FreedSlots = 1080;
constexpr struct { std::uint16_t offset; std::uint16_t mask; } freedRing[FreedClasses] = {
    {0, 511}, {512, 255}, {768, 127}, {896, 63}, {960, 31}, {992, 15}, {1008, 15}, {1024, 15}, {1040, 15}, {1056, 7}, {1064, 7}, {1072, 7},
};

struct FreedRing {
    void* slots[FreedSlots];
    std::uint32_t next[FreedClasses];
};

constexpr unsigned FreedClass(std::size_t size) noexcept {
    if (size <= 16) return 0;
    return static_cast<unsigned>(std::bit_width(size - 1) - 4);
}

static_assert(FreedClass(ue::FreedKeepBytes) + 1 == FreedClasses);

pthread_key_t freedKey;
pthread_once_t freedOnce = PTHREAD_ONCE_INIT;
bool freedKeyReady = false;

void DestroyRing(void* argument);

void CreateFreedKey() {
    freedKeyReady = pthread_key_create(&freedKey, DestroyRing) == 0;
}

FreedRing* ThreadRing(bool create) {
    pthread_once(&freedOnce, CreateFreedKey);
    if (!freedKeyReady) return nullptr;
    auto* ring = static_cast<FreedRing*>(pthread_getspecific(freedKey));
    if (ring == nullptr && create) {
        ring = static_cast<FreedRing*>(std::calloc(1, sizeof(FreedRing)));
        if (ring != nullptr && pthread_setspecific(freedKey, ring) != 0) {
            std::free(ring);
            ring = nullptr;
        }
    }
    return ring;
}

void DestroyRing(void* argument) {
    auto* ring = static_cast<FreedRing*>(argument);
    for (void*& slot : ring->slots) {
        if (slot != nullptr) ReleaseHeld(slot);
        slot = nullptr;
    }
    std::free(ring);
}

void Release(void* pointer) {
    if (pointer == nullptr) return;
    IUeAllocatorBackend& backend = Backend();
    const std::size_t size = backend.UsableSize(pointer);
    Account(-static_cast<std::int64_t>(size), -1);
    if (size <= ue::FreedKeepBytes) {
        FreedRing* ring = ThreadRing(true);
        if (ring != nullptr) {
            const unsigned index = FreedClass(size);
            const unsigned slot = freedRing[index].offset + (ring->next[index]++ & freedRing[index].mask);
            void* const displaced = ring->slots[slot];
            ring->slots[slot] = pointer;
            pointer = displaced;
        }
    }
    if (pointer != nullptr) ReleaseHeld(pointer);
}

struct alignas(16) HostVtable {
    void* header[2];
    void* slots[UeSlotCapacity];
};

constexpr std::size_t NameProbeBytes = 64;

bool NameAt(std::uint64_t address) {
    std::array<char16_t, std::size(UeAllocatorName)> wide{};
    if (GuestCopyIn_nid_no_patch(wide.data(), reinterpret_cast<const void*>(address), sizeof(wide)) &&
        std::equal(std::begin(UeAllocatorName), std::end(UeAllocatorName), wide.begin())) return true;
    std::array<char, std::size(UeAllocatorNarrowName)> narrow{};
    return GuestCopyIn_nid_no_patch(narrow.data(), reinterpret_cast<const void*>(address), sizeof(narrow)) &&
        std::equal(std::begin(UeAllocatorNarrowName), std::end(UeAllocatorNarrowName), narrow.begin());
}

bool ReferencesName(std::uint64_t getter) {
    std::array<std::uint8_t, NameProbeBytes> code{};
    std::size_t obtained = 0;
    for (std::size_t want = NameProbeBytes; want >= 16; want /= 2) {
        if (GuestCopyIn_nid_no_patch(code.data(), reinterpret_cast<const void*>(getter), want)) {
            obtained = want;
            break;
        }
    }
    for (std::size_t at = 0; at + 6 <= obtained; ++at) {
        std::size_t opcode = at;
        if ((code[at] & 0xf0) == 0x40) {
            if (at + 7 > obtained) break;
            ++opcode;
        }
        if (code[opcode] != 0x8d || (code[opcode + 1] & 0xc7) != 0x05) continue;
        std::int32_t displacement = 0;
        std::memcpy(&displacement, &code[opcode + 2], sizeof(displacement));
        if (NameAt(getter + opcode + 6 + static_cast<std::int64_t>(displacement))) return true;
    }
    return false;
}

struct Installed {
    const void* guest;
    std::uint32_t nameSlot;
    HostVtable* host;
};

std::mutex installMutex;
std::vector<Installed> installed;

HostVtable* HostVtableFor(const void* guest, void* const* slots, const UeSlotLayout& layout) {
    for (const Installed& existing : installed) {
        if (existing.guest == guest && existing.nameSlot == layout.nameSlot) return existing.host;
    }
    HostVtable* const host = new (std::nothrow) HostVtable();
    if (host == nullptr) OutOfMemory("the host vtable", sizeof(HostVtable), alignof(HostVtable));
    std::copy(slots, slots + 2 + layout.nslot, host->header);
    void** const table = host->slots;
    table[layout.malloc] = reinterpret_cast<void*>(&UeMalloc_nid_no_patch);
    if (layout.tryMalloc != 0) table[layout.tryMalloc] = reinterpret_cast<void*>(&UeTryMalloc_nid_no_patch);
    table[layout.realloc] = reinterpret_cast<void*>(&UeRealloc_nid_no_patch);
    if (layout.tryRealloc != 0) table[layout.tryRealloc] = reinterpret_cast<void*>(&UeTryRealloc_nid_no_patch);
    table[layout.free] = reinterpret_cast<void*>(&UeFree_nid_no_patch);
    table[layout.quantize] = reinterpret_cast<void*>(&UeQuantizeSize_nid_no_patch);
    table[layout.getSize] = reinterpret_cast<void*>(&UeGetAllocationSize_nid_no_patch);
    for (const std::uint32_t slot : layout.trim) {
        if (slot != 0) table[slot] = reinterpret_cast<void*>(&UeTrim_nid_no_patch);
    }
    for (const std::uint32_t slot : layout.nothing) {
        if (slot != 0) table[slot] = reinterpret_cast<void*>(&UeNothing_nid_no_patch);
    }
    installed.push_back(Installed{guest, layout.nameSlot, host});
    return host;
}

bool LayoutSlotsFit(const UeSlotLayout& layout) noexcept {
    const auto inside = [&layout](std::uint32_t slot) { return slot < layout.nslot; };
    if (!inside(layout.nameSlot) || !inside(layout.malloc) || !inside(layout.realloc) || !inside(layout.free) || !inside(layout.quantize) || !inside(layout.getSize)) return false;
    if (!inside(layout.tryMalloc) || !inside(layout.tryRealloc)) return false;
    for (const std::uint32_t slot : layout.trim) {
        if (!inside(slot)) return false;
    }
    for (const std::uint32_t slot : layout.nothing) {
        if (!inside(slot)) return false;
    }
    return true;
}

}

namespace ue {

std::size_t AlignmentOf(std::size_t size, std::uint32_t alignment) noexcept {
    const std::size_t minimum = size >= 0x10000 ? 0x10000 : 16;
    const bool power = alignment != 0 && (alignment & (alignment - 1)) == 0;
    return power && alignment > minimum ? alignment : minimum;
}

const char* Describe(InstallError error) noexcept {
    switch (error) {
    case InstallError::None: return "installed";
    case InstallError::NoImage: return "the guest image of the call is not registered";
    case InstallError::UnknownLayout: return "the name getter's slot names no layout the host knows";
    case InstallError::BadLayout: return "the layout names a slot outside the vtable";
    case InstallError::TooManySlots: return "the vtable has more slots than the host holds";
    case InstallError::UnreadableVtable: return "the guest vtable cannot be read";
    case InstallError::EmptySlot: return "a vtable slot is empty";
    case InstallError::BadNameGetter: return "the name getter does not reference the allocator's name";
    case InstallError::UnwritableObject: return "the allocator object cannot be written";
    }
    return "unknown";
}

std::size_t OutstandingBytes() noexcept {
    return static_cast<std::size_t>(usedBytes.load(std::memory_order_relaxed));
}

std::uint64_t OutstandingBlocks() noexcept {
    return liveBlocks.load(std::memory_order_relaxed);
}

std::uint64_t HeldBlocks() noexcept {
    return heldBlocks.load(std::memory_order_relaxed);
}

void* TryMalloc(std::size_t size, std::uint32_t alignment) {
    void* const pointer = Backend().Allocate(size, AlignmentOf(size, alignment));
    if (pointer != nullptr) {
        Account(static_cast<std::int64_t>(Backend().UsableSize(pointer)), 1);
        heldBlocks.fetch_add(1, std::memory_order_relaxed);
    }
    return pointer;
}

void Free(void* pointer) {
    Release(pointer);
}

void DrainThread() {
    pthread_once(&freedOnce, CreateFreedKey);
    if (!freedKeyReady) return;
    FreedRing* const ring = static_cast<FreedRing*>(pthread_getspecific(freedKey));
    if (ring == nullptr) return;
    pthread_setspecific(freedKey, nullptr);
    DestroyRing(ring);
}

bool AllocationSize(const void* pointer, std::size_t& size) {
    if (pointer == nullptr) return false;
    size = Backend().UsableSize(pointer);
    return true;
}

std::size_t QuantizeSize(std::size_t size) {
    return Backend().GoodSize(size);
}

void* TryRealloc(void* pointer, std::size_t size, std::uint32_t alignment) {
    if (pointer == nullptr) return TryMalloc(size, alignment);
    if (size == 0) {
        Release(pointer);
        return nullptr;
    }
    IUeAllocatorBackend& backend = Backend();
    const std::size_t old = backend.UsableSize(pointer);
    const std::size_t wanted = AlignmentOf(size, alignment);
    if (old <= FreedKeepBytes) {
        if (size <= old && (size > old / 2 || backend.GoodSize(size) >= old) && reinterpret_cast<std::uint64_t>(pointer) % wanted == 0) return pointer;
        void* const moved = TryMalloc(size, alignment);
        if (moved == nullptr) return nullptr;
        std::memcpy(moved, pointer, old < size ? old : size);
        Release(pointer);
        return moved;
    }
    void* const resized = backend.Reallocate(pointer, size);
    if (resized == nullptr) return nullptr;
    Account(static_cast<std::int64_t>(backend.UsableSize(resized)) - static_cast<std::int64_t>(old), 0);
    if (reinterpret_cast<std::uint64_t>(resized) % wanted == 0) return resized;
    void* const aligned = TryMalloc(size, alignment);
    if (aligned == nullptr) {
        if (resized == pointer) return nullptr;
        OutOfMemory("aligning a moved block", size, wanted);
    }
    std::memcpy(aligned, resized, old < size ? old : size);
    Release(resized);
    return aligned;
}

InstallError Install(void* self, std::uint64_t imageBase, std::uint32_t vtableImageOffset, const UeSlotLayout& layout) {
    if (layout.nslot > UeSlotCapacity) return InstallError::TooManySlots;
    if (!LayoutSlotsFit(layout)) return InstallError::BadLayout;
    if (!GuestWritable_nid_no_patch(self, sizeof(void*))) return InstallError::UnwritableObject;
    std::array<void*, 2 + UeSlotCapacity> guest{};
    const auto vtable = reinterpret_cast<const void*>(imageBase + vtableImageOffset);
    if (!GuestCopyIn_nid_no_patch(guest.data(), static_cast<const std::byte*>(vtable) - 2 * sizeof(void*), (2 + layout.nslot) * sizeof(void*)))
        return InstallError::UnreadableVtable;
    for (std::size_t slot = 0; slot < layout.nslot; ++slot) {
        if (guest[2 + slot] == nullptr) return InstallError::EmptySlot;
    }
    if (!ReferencesName(reinterpret_cast<std::uint64_t>(guest[2 + layout.nameSlot]))) return InstallError::BadNameGetter;
    HostVtable* host = nullptr;
    {
        const std::lock_guard lock(installMutex);
        host = HostVtableFor(vtable, guest.data(), layout);
    }
    void* const pointer = host->slots;
    if (!GuestCopyOut_nid_no_patch(self, &pointer, sizeof(pointer))) return InstallError::UnwritableObject;
    UeReportInstalled(UeSlotLayoutName(layout), layout.nameSlot, layout.nslot, self, vtable);
    return InstallError::None;
}

InstallError Install(void* self, std::uint64_t imageBase, std::uint32_t vtableImageOffset, std::uint32_t layoutKey) {
    const UeSlotLayout* const layout = UeFindSlotLayout(layoutKey);
    if (layout == nullptr) return InstallError::UnknownLayout;
    return Install(self, imageBase, vtableImageOffset, *layout);
}

void Refuse(InstallError error, const void* self, std::uint32_t vtableImageOffset, std::uint32_t layoutKey) {
    std::fprintf(stderr, "rx: ue allocator: not installed: %s (layout key %u, vtable image offset 0x%x, object %p)\n", Describe(error), layoutKey, vtableImageOffset, self);
    std::abort();
}

}

void* APS5_VABI UeMalloc_nid_no_patch(void* self, std::size_t size, std::uint32_t alignment) {
    static_cast<void>(self);
    void* const pointer = ue::TryMalloc(size, alignment);
    if (pointer == nullptr) OutOfMemory("Malloc", size, ue::AlignmentOf(size, alignment));
    return pointer;
}

void* APS5_VABI UeTryMalloc_nid_no_patch(void* self, std::size_t size, std::uint32_t alignment) {
    static_cast<void>(self);
    return ue::TryMalloc(size, alignment);
}

void* APS5_VABI UeRealloc_nid_no_patch(void* self, void* pointer, std::size_t size, std::uint32_t alignment) {
    static_cast<void>(self);
    void* const resized = ue::TryRealloc(pointer, size, alignment);
    if (resized == nullptr && size != 0) OutOfMemory("Realloc", size, ue::AlignmentOf(size, alignment));
    return resized;
}

void* APS5_VABI UeTryRealloc_nid_no_patch(void* self, void* pointer, std::size_t size, std::uint32_t alignment) {
    static_cast<void>(self);
    return ue::TryRealloc(pointer, size, alignment);
}

void APS5_VABI UeFree_nid_no_patch(void* self, void* pointer) {
    static_cast<void>(self);
    ue::Free(pointer);
}

std::size_t APS5_VABI UeQuantizeSize_nid_no_patch(void* self, std::size_t size, std::uint32_t alignment) {
    static_cast<void>(self);
    static_cast<void>(alignment);
    return ue::QuantizeSize(size);
}

bool APS5_VABI UeGetAllocationSize_nid_no_patch(void* self, void* pointer, std::size_t* sizeOut) {
    static_cast<void>(self);
    std::size_t size = 0;
    if (sizeOut == nullptr || !ue::AllocationSize(pointer, size)) return false;
    return GuestCopyOut_nid_no_patch(sizeOut, &size, sizeof(size));
}

void APS5_VABI UeTrim_nid_no_patch(void* self) {
    static_cast<void>(self);
    ue::DrainThread();
}

void APS5_VABI UeNothing_nid_no_patch(void* self) {
    static_cast<void>(self);
}

#if defined(APS5_RX_GUEST)

void* APS5_VABI UeInstall_nid_no_patch(void* self, std::uint32_t vtableImageOffset, std::uint32_t layoutKey) {
    const rx::GuestContext* const context = rx::CurrentContext();
    const std::uint64_t imageBase = rx::ModuleBaseOf(rx::Load<std::uint64_t>(context->gpr[rx::Rsp]));
    const ue::InstallError error = imageBase == 0 ? ue::InstallError::NoImage : ue::Install(self, imageBase, vtableImageOffset, layoutKey);
    if (error != ue::InstallError::None) ue::Refuse(error, self, vtableImageOffset, layoutKey);
    return self;
}

namespace {

[[maybe_unused]] const bool installRegistered = [] {
    rx::RegisterHost(kUeInstallAddress, &rx::Bridge<&UeInstall_nid_no_patch>);
    return true;
}();

}

#else

void* APS5_VABI UeInstall_nid_no_patch(void* self, std::uint32_t vtableImageOffset, std::uint32_t layoutKey) {
    static_cast<void>(self);
    static_cast<void>(vtableImageOffset);
    static_cast<void>(layoutKey);
    std::fprintf(stderr, "rx: ue allocator: the install entry was called without an rx guest\n");
    std::abort();
}

#endif
