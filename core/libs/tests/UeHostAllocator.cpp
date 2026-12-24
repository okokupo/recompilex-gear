#include "prx/libkernel/UeAllocator/UeAllocator.hpp"
#include "prx/libkernel/UeAllocator/Diagnostics.hpp"
#include "prx/libkernel/UeAllocator/include/UeAllocator.hpp"
#if defined(APS5_RX_GUEST)
#include "rx/Bridge.hpp"
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#if !defined(_WIN32)
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#if defined(APS5_RX_GUEST)
std::uint64_t rx_module_base = 0;
extern "C" rx::GuestFunction rx_lookup(std::uint64_t) { return nullptr; }
#endif

namespace {

int failures = 0;
int checks = 0;

void Check(bool condition, const char* what) {
    ++checks;
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL %s\n", what);
    }
}

using Malloc = void* (*)(void*, std::size_t, std::uint32_t);
using Realloc = void* (*)(void*, void*, std::size_t, std::uint32_t);
using Free = void (*)(void*, void*);
using AllocationSize = bool (*)(void*, void*, std::size_t*);
using Method = void (*)(void*);

std::uint32_t LayoutKey(std::uint32_t key) noexcept {
    volatile std::uint32_t value = key;
    return value;
}

constexpr std::uint64_t ReturnMagic = 0x00007f5e5e5e5e5eull;

struct Image {
    static constexpr std::uint64_t Header = 0x10000 - 16;
    static constexpr std::uint64_t Vtable = 0x10000;
    static constexpr std::uint64_t Code = 0x20000;
    static constexpr std::uint64_t Getter = 0x30000;
    static constexpr std::uint64_t Name = 0x31000;
    static constexpr std::uint64_t ObjectOffset = 0x40000;
    static constexpr std::size_t Bytes = 0x50000;

    enum class GetterForm { Wide, WideRexR, Narrow, NoLea, WrongName };

    std::vector<std::byte> bytes = std::vector<std::byte>(Bytes);

    std::uint64_t Base() const { return reinterpret_cast<std::uint64_t>(bytes.data()); }
    std::byte* At(std::uint64_t offset) { return bytes.data() + offset; }
    void* Object() { return At(ObjectOffset); }

    void Build(const UeSlotLayout& layout, GetterForm form = GetterForm::Wide, bool emptySlot16 = false) {
        std::fill(bytes.begin(), bytes.end(), std::byte{0});
        void** const header = reinterpret_cast<void**>(At(Header));
        header[1] = At(Code + 0x800);
        void** const slots = reinterpret_cast<void**>(At(Vtable));
        for (std::uint32_t slot = 0; slot < layout.nslot; ++slot) slots[slot] = At(Code + slot * 16);
        if (emptySlot16) slots[16] = nullptr;
        slots[layout.nameSlot] = At(Getter);
        std::uint8_t* const code = reinterpret_cast<std::uint8_t*>(At(Getter));
        code[0] = 0x55;
        code[1] = 0x48;
        code[2] = 0x89;
        code[3] = 0xe5;
        if (form == GetterForm::NoLea) {
            code[4] = 0x31;
            code[5] = 0xc0;
            code[6] = 0xc3;
        } else {
            std::size_t at = 4;
            if (form == GetterForm::WideRexR) code[at++] = 0x4c;
            else if (form != GetterForm::Narrow) code[at++] = 0x48;
            code[at++] = 0x8d;
            code[at++] = 0x05;
            const auto displacement = static_cast<std::int32_t>(static_cast<std::int64_t>(Name) - static_cast<std::int64_t>(Getter + at + 4));
            std::memcpy(code + at, &displacement, sizeof(displacement));
            at += 4;
            code[at++] = 0x5d;
            code[at] = 0xc3;
        }
        const char16_t* const text = form == GetterForm::WrongName ? u"Binned2" : u"Binned3";
        char16_t* const wide = reinterpret_cast<char16_t*>(At(Name));
        for (std::size_t index = 0; index < 7; ++index) wide[index] = text[index];
        if (form == GetterForm::Narrow) std::memcpy(At(Name), "Binned3", 8);
        std::memset(Object(), 0, 64);
    }
};

void TestAlignment() {
    Check(ue::AlignmentOf(0x20000, 2) == 0x10000, "a block of 128 KiB asked for alignment 2 gets 64 KiB");
    Check(ue::AlignmentOf(0xffff, 0) == 16, "a small block with the default alignment gets 16");
    Check(ue::AlignmentOf(0, 0) == 16, "a zero-size block gets 16");
    Check(ue::AlignmentOf(16, 4096) == 4096, "a requested alignment above the minimum is kept");
    Check(ue::AlignmentOf(0x10000, 0x100000) == 0x100000, "a large block keeps a larger requested alignment");
    Check(ue::AlignmentOf(0x10000, 100000) == 0x10000 && ue::AlignmentOf(16, 48) == 16, "a requested alignment that is not a power of two is ignored");
    constexpr std::size_t sizes[] = {0, 1, 15, 16, 17, 1024, 0xffff, 0x10000, 0x10001, 1u << 20};
    constexpr std::uint32_t alignments[] = {0, 1, 2, 3, 4, 8, 16, 32, 64, 4096, 65536, 1u << 20};
    for (const std::size_t size : sizes) {
        for (const std::uint32_t alignment : alignments) {
            std::uint8_t* const pointer = static_cast<std::uint8_t*>(ue::TryMalloc(size, alignment));
            if (pointer == nullptr) {
                Check(false, "TryMalloc returns a block");
                continue;
            }
            const std::size_t wanted = std::max<std::size_t>(alignment, size >= 0x10000 ? 0x10000 : 16);
            Check(reinterpret_cast<std::uint64_t>(pointer) % wanted == 0, "the block meets the effective alignment");
            std::size_t usable = 0;
            Check(ue::AllocationSize(pointer, usable) && usable >= (size != 0 ? size : 1), "the usable size covers the request");
            std::memset(pointer, static_cast<int>(size + alignment), size);
            ue::Free(pointer);
        }
    }
}

void TestMallocZero() {
    void* const first = ue::TryMalloc(0, 0);
    void* const second = UeMalloc_nid_no_patch(nullptr, 0, 0);
    Check(first != nullptr && second != nullptr && first != second, "Malloc(0) gives two distinct blocks");
    std::size_t size = 0;
    Check(ue::AllocationSize(first, size) && size >= 1, "Malloc(0) gives a block with a size");
    ue::Free(first);
    ue::Free(second);
}

void TestQuantize() {
    std::size_t previous = 0;
    for (std::size_t size = 0; size <= 4096; ++size) {
        const std::size_t quantized = UeQuantizeSize_nid_no_patch(nullptr, size, 0);
        Check(quantized >= size, "QuantizeSize is at least the size");
        Check(quantized >= previous, "QuantizeSize never decreases");
        previous = quantized;
    }
    for (const std::size_t size : {std::size_t(1) << 20, (std::size_t(1) << 20) + 1, std::size_t(1) << 30, std::size_t(1) << 40, SIZE_MAX - 5, SIZE_MAX}) {
        const std::size_t quantized = ue::QuantizeSize(size);
        Check(quantized >= size && quantized >= previous, "QuantizeSize stays monotonic for large sizes");
        previous = quantized;
    }
    Check(previous == SIZE_MAX, "QuantizeSize saturates at SIZE_MAX");
}

void TestFreedContent() {
    ue::DrainThread();
    const std::uint64_t held = ue::HeldBlocks();
    std::uint8_t* const pointer = static_cast<std::uint8_t*>(ue::TryMalloc(64, 0));
    std::size_t usable = 0;
    Check(ue::AllocationSize(pointer, usable), "the block has a size");
    std::memset(pointer, 0x5a, usable);
    ue::Free(pointer);
    bool intact = true;
    for (std::size_t index = 0; index < usable; ++index) intact = intact && pointer[index] == 0x5a;
    Check(intact, "a freed small block keeps its contents");
    Check(ue::OutstandingBlocks() == 0 && ue::HeldBlocks() == held + 1, "the freed block is out of use but still held by the thread ring");
    ue::DrainThread();
    Check(ue::HeldBlocks() == held, "Trim drains the thread ring");
    std::vector<std::uint8_t*> blocks;
    for (unsigned index = 0; index < 130; ++index) blocks.push_back(static_cast<std::uint8_t*>(ue::TryMalloc(64, 0)));
    Check(ue::HeldBlocks() == held + 130, "130 blocks are held");
    for (std::uint8_t* block : blocks) ue::Free(block);
    Check(ue::OutstandingBlocks() == 0, "all 130 blocks are out of use");
    Check(ue::HeldBlocks() == held + 128, "the ring of the 64-byte class keeps 128 freed blocks and releases the rest");
    ue::DrainThread();
    Check(ue::HeldBlocks() == held, "the drained ring releases every block");
    const std::uint64_t beforeLarge = ue::HeldBlocks();
    std::uint8_t* const large = static_cast<std::uint8_t*>(ue::TryMalloc(ue::FreedKeepBytes + 16, 0));
    Check(ue::HeldBlocks() == beforeLarge + 1, "a block above the ring limit is held while in use");
    ue::Free(large);
    Check(ue::HeldBlocks() == beforeLarge, "a freed block above the ring limit goes back at once");
}

void TestRealloc() {
    std::uint8_t* const pointer = static_cast<std::uint8_t*>(ue::TryRealloc(nullptr, 100, 0));
    Check(pointer != nullptr, "Realloc(null, n) allocates");
    for (unsigned index = 0; index < 100; ++index) pointer[index] = static_cast<std::uint8_t>(index);
    std::uint8_t* const grown = static_cast<std::uint8_t*>(UeRealloc_nid_no_patch(nullptr, pointer, 200, 0));
    bool intact = grown != nullptr;
    for (unsigned index = 0; intact && index < 100; ++index) intact = grown[index] == static_cast<std::uint8_t>(index);
    Check(intact, "Realloc keeps the contents when it grows a small block");
    std::uint8_t* const trimmed = static_cast<std::uint8_t*>(ue::TryRealloc(grown, 150, 0));
    Check(trimmed == grown, "a shrink that keeps more than half of a small block stays in place");
    std::uint8_t* const halved = static_cast<std::uint8_t*>(ue::TryRealloc(trimmed, 50, 0));
    intact = halved != nullptr;
    for (unsigned index = 0; intact && index < 50; ++index) intact = halved[index] == static_cast<std::uint8_t>(index);
    Check(intact, "a shrink past half keeps the remaining contents");
    Check(ue::TryRealloc(halved, 0, 0) == nullptr, "Realloc(p, 0) frees and returns null");
    std::uint8_t* const plain = static_cast<std::uint8_t*>(ue::TryMalloc(40000, 0));
    for (unsigned index = 0; index < 40000; ++index) plain[index] = static_cast<std::uint8_t>(index * 7);
    std::uint8_t* const aligned = static_cast<std::uint8_t*>(ue::TryRealloc(plain, 100000, 0x10000));
    intact = aligned != nullptr && reinterpret_cast<std::uint64_t>(aligned) % 0x10000 == 0;
    for (unsigned index = 0; intact && index < 40000; ++index) intact = aligned[index] == static_cast<std::uint8_t>(index * 7);
    Check(intact, "a large block resized to a larger alignment keeps its contents and meets the alignment");
    std::uint8_t* const big = static_cast<std::uint8_t*>(ue::TryMalloc(1u << 20, 0));
    std::memset(big, 0x33, 1u << 20);
    std::uint8_t* const bigger = static_cast<std::uint8_t*>(ue::TryRealloc(big, 2u << 20, 0));
    intact = bigger != nullptr;
    for (unsigned index = 0; intact && index < (1u << 20); index += 997) intact = bigger[index] == 0x33;
    Check(intact, "a large block keeps its contents through the backend's reallocation");
    std::size_t usable = 0;
    Check(ue::AllocationSize(bigger, usable) && usable >= 2u << 20, "the grown block reports its new size");
    ue::Free(bigger);
    ue::Free(aligned);
}

void TestTryMallocHuge() {
    Check(ue::TryMalloc(SIZE_MAX / 2, 0) == nullptr, "TryMalloc of half the address space returns null");
    Check(UeTryMalloc_nid_no_patch(nullptr, SIZE_MAX, 0) == nullptr, "TryMalloc of SIZE_MAX returns null");
    std::uint8_t* const pointer = static_cast<std::uint8_t*>(ue::TryMalloc(64, 0));
    std::memset(pointer, 0x66, 64);
    Check(ue::TryRealloc(pointer, SIZE_MAX / 2, 0) == nullptr, "TryRealloc to half the address space returns null");
    Check(pointer[0] == 0x66 && pointer[63] == 0x66, "the block a failed TryRealloc named is intact");
    Check(ue::TryRealloc(pointer, 64, 0) == pointer, "a failed TryRealloc leaves a block that still reallocates in place");
    ue::Free(pointer);
}

void TestThreads() {
    ue::DrainThread();
    std::atomic<unsigned> bad{0};
    std::vector<std::thread> threads;
    for (unsigned thread = 0; thread < 8; ++thread) {
        threads.emplace_back([thread, &bad] {
            std::vector<std::uint8_t> saved;
            for (unsigned round = 0; round < 3000; ++round) {
                const std::size_t size = 16 + (round * 37 + thread * 11) % 8192;
                std::uint8_t* pointer = static_cast<std::uint8_t*>(ue::TryMalloc(size, round % 3 == 0 ? 64 : 0));
                if (pointer == nullptr) {
                    ++bad;
                    return;
                }
                for (std::size_t index = 0; index < size; ++index) pointer[index] = static_cast<std::uint8_t>(index + thread);
                saved.assign(pointer, pointer + size);
                pointer = static_cast<std::uint8_t*>(ue::TryRealloc(pointer, size + 100, 0));
                if (pointer == nullptr || !std::equal(saved.begin(), saved.end(), pointer)) ++bad;
                if (round % 5 == 0) {
                    std::uint8_t* const other = static_cast<std::uint8_t*>(ue::TryMalloc(size / 2 + 1, 0));
                    std::size_t otherSize = 0;
                    ue::AllocationSize(other, otherSize);
                    std::memset(other, 0x11, otherSize);
                    ue::Free(other);
                    if (!std::equal(saved.begin(), saved.end(), pointer)) ++bad;
                    if (!std::all_of(other, other + otherSize, [](std::uint8_t value) { return value == 0x11; })) ++bad;
                }
                ue::Free(pointer);
            }
        });
    }
    for (std::thread& worker : threads) worker.join();
    Check(bad == 0, "eight threads allocate, resize and free without losing contents");
    Check(ue::OutstandingBytes() == 0 && ue::OutstandingBlocks() == 0, "nothing is in use once the threads are done");
    Check(ue::HeldBlocks() == 0, "thread exit drains every ring");
}

void TestInstall() {
    Image image;
    const UeSlotLayout* const layout = UeFindSlotLayout(LayoutKey(22));
    Check(layout != nullptr && layout->nslot == 26 && layout->nameSlot == 22, "the layout keyed by slot 22 is the 26-slot one");
    const UeSlotLayout* const old = UeFindSlotLayout(LayoutKey(17));
    Check(old != nullptr && old->tryMalloc == 0 && old->tryRealloc == 0, "the 4.24 layout has no TryMalloc or TryRealloc");
    if (layout == nullptr || old == nullptr) return;
    image.Build(*layout);
    void* const object = image.Object();
    Check(ue::Install(object, image.Base(), Image::Vtable, 22u) == ue::InstallError::None, "Install accepts a well-formed 26-slot vtable");
    void** const host = *static_cast<void***>(object);
    void** const guest = reinterpret_cast<void**>(image.At(Image::Vtable));
    if (host == nullptr || host == guest) {
        Check(false, "the object points at the host vtable");
        return;
    }
    Check(host[-2] == guest[-2] && host[-1] == guest[-1], "the host vtable keeps the guest's header words");
    Check(host[22] == guest[22] && host[22] == image.At(Image::Getter), "the name getter stays the guest's function");
    Check(host[6] == reinterpret_cast<void*>(&UeMalloc_nid_no_patch) && host[7] == reinterpret_cast<void*>(&UeTryMalloc_nid_no_patch), "Malloc and TryMalloc are the host's");
    Check(host[8] == reinterpret_cast<void*>(&UeRealloc_nid_no_patch) && host[9] == reinterpret_cast<void*>(&UeTryRealloc_nid_no_patch), "Realloc and TryRealloc are the host's");
    Check(host[10] == reinterpret_cast<void*>(&UeFree_nid_no_patch) && host[11] == reinterpret_cast<void*>(&UeQuantizeSize_nid_no_patch), "Free and QuantizeSize are the host's");
    Check(host[12] == reinterpret_cast<void*>(&UeGetAllocationSize_nid_no_patch), "GetAllocationSize is the host's");
    Check(host[13] == reinterpret_cast<void*>(&UeTrim_nid_no_patch) && host[15] == reinterpret_cast<void*>(&UeTrim_nid_no_patch), "Trim and the TLS cache teardown drain the ring");
    Check(host[14] == reinterpret_cast<void*>(&UeNothing_nid_no_patch) && host[19] == reinterpret_cast<void*>(&UeNothing_nid_no_patch), "the TLS cache setup and DumpAllocatorStats do nothing");
    bool kept = true;
    for (const std::uint32_t slot : {0u, 1u, 2u, 3u, 4u, 5u, 16u, 17u, 18u, 20u, 21u, 23u, 24u, 25u}) kept = kept && host[slot] == guest[slot];
    Check(kept, "the other slots stay the guest's functions");
    void* const block = reinterpret_cast<Malloc>(host[layout->malloc])(object, 100, 0);
    std::size_t size = 0;
    Check(block != nullptr && reinterpret_cast<AllocationSize>(host[layout->getSize])(object, block, &size) && size >= 100, "the installed vtable allocates and sizes");
    void* const resized = reinterpret_cast<Realloc>(host[layout->realloc])(object, block, 200, 0);
    Check(resized != nullptr, "the installed vtable reallocates");
    reinterpret_cast<Method>(host[layout->trim[0]])(object);
    reinterpret_cast<Method>(host[layout->trim[1]])(object);
    reinterpret_cast<Method>(host[layout->nothing[0]])(object);
    reinterpret_cast<Method>(host[layout->nothing[1]])(object);
    reinterpret_cast<Free>(host[layout->free])(object, resized);
    Check(ue::OutstandingBlocks() == 0, "the installed vtable frees");
    void* const second = image.At(Image::ObjectOffset + 128);
    Check(ue::Install(second, image.Base(), Image::Vtable, 22u) == ue::InstallError::None && *static_cast<void***>(second) == host, "a second object gets the same host vtable");
    Check(ue::Install(object, image.Base(), Image::Vtable, 22u) == ue::InstallError::None, "installing again is harmless");
    Check(ue::Install(object, image.Base(), Image::Vtable, 21u) == ue::InstallError::UnknownLayout, "an unknown layout key is refused");
    UeSlotLayout oversized = *layout;
    oversized.nslot = UeSlotCapacity + 1;
    Check(ue::Install(object, image.Base(), Image::Vtable, oversized) == ue::InstallError::TooManySlots, "a layout with more slots than the host holds is refused");
    UeSlotLayout stray = *layout;
    stray.free = stray.nslot;
    Check(ue::Install(object, image.Base(), Image::Vtable, stray) == ue::InstallError::BadLayout, "a layout naming a slot outside the vtable is refused");
    for (const Image::GetterForm form : {Image::GetterForm::NoLea, Image::GetterForm::WrongName}) {
        image.Build(*layout, form);
        Check(ue::Install(object, image.Base(), Image::Vtable, 22u) == ue::InstallError::BadNameGetter, "a name getter that does not reference the name is refused");
    }
    image.Build(*layout, Image::GetterForm::WideRexR);
    Check(ue::Install(object, image.Base(), Image::Vtable, 22u) == ue::InstallError::None, "a getter whose lea has a REX.R prefix is accepted");
    image.Build(*layout, Image::GetterForm::Narrow);
    Check(ue::Install(object, image.Base(), Image::Vtable, 22u) == ue::InstallError::None, "a getter that names the allocator in ASCII is accepted");
    image.Build(*layout, Image::GetterForm::Wide, true);
    Check(ue::Install(object, image.Base(), Image::Vtable, 22u) == ue::InstallError::EmptySlot, "an empty vtable slot is refused");
#if !defined(_WIN32)
    void* const none = mmap(nullptr, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (none != MAP_FAILED) {
        Check(ue::Install(none, image.Base(), Image::Vtable, 22u) == ue::InstallError::UnwritableObject, "an object that cannot be written is refused");
        Check(ue::Install(object, reinterpret_cast<std::uint64_t>(none), 0, 22u) == ue::InstallError::UnreadableVtable, "a vtable in unreadable memory is refused");
        munmap(none, 4096);
    }
#endif
    image.Build(*old);
    Check(ue::Install(object, image.Base(), Image::Vtable, 17u) == ue::InstallError::None, "the 18-slot layout installs");
    void** const oldHost = *static_cast<void***>(object);
    void** const oldGuest = reinterpret_cast<void**>(image.At(Image::Vtable));
    if (oldHost == nullptr || oldHost == oldGuest) {
        Check(false, "the object points at the host vtable of the 18-slot layout");
        return;
    }
    Check(oldHost[old->malloc] == reinterpret_cast<void*>(&UeMalloc_nid_no_patch) && oldHost[old->free] == reinterpret_cast<void*>(&UeFree_nid_no_patch), "the 4.24 layout gets Malloc and Free at its own slots");
    Check(oldHost[0] == oldGuest[0] && oldHost[1] == oldGuest[1], "a layout without TryMalloc keeps the destructors");
}

#if !defined(_WIN32)

int RunChild(void (*body)(), std::string& text) {
    int descriptors[2];
    if (pipe(descriptors) != 0) return -1;
    std::fflush(stderr);
    const pid_t child = fork();
    if (child == 0) {
        close(descriptors[0]);
        dup2(descriptors[1], 2);
        close(descriptors[1]);
        body();
        std::fflush(stderr);
        _exit(0);
    }
    close(descriptors[1]);
    char buffer[512];
    ssize_t got = 0;
    while ((got = read(descriptors[0], buffer, sizeof buffer)) > 0) text.append(buffer, static_cast<std::size_t>(got));
    close(descriptors[0]);
    int status = 0;
    waitpid(child, &status, 0);
    return status;
}

bool ChildAborts(const char* expected, void (*body)()) {
    std::string text;
    const int status = RunChild(body, text);
    return WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT && text.find(expected) != std::string::npos;
}

unsigned LineCount(const std::string& text) {
    return static_cast<unsigned>(std::count(text.begin(), text.end(), '\n'));
}

void CallReportTwenty() {
    for (unsigned record = 0; record < 20; ++record) UeReportDirectMemory("sceKernelAllocateDirectMemory", 0x1000, 4096, 0);
}

void CallReportTwentyWanted() {
    setenv("APS5_DIRECT_MEMORY_MAP_LOG", "1", 1);
    CallReportTwenty();
}

void CallInstallForLine() {
    Image image;
    const UeSlotLayout* const layout = UeFindSlotLayout(LayoutKey(22));
    if (layout == nullptr) return;
    image.Build(*layout);
    static_cast<void>(ue::Install(image.Object(), image.Base(), Image::Vtable, 22u));
}

void TestDiagnostics() {
    std::string text;
    Check(RunChild(CallReportTwenty, text) == 0 && text.empty(), "direct memory addresses are not recorded unless APS5_DIRECT_MEMORY_MAP_LOG is set");
    text.clear();
    Check(RunChild(CallReportTwentyWanted, text) == 0 && LineCount(text) == 16, "the first 16 direct memory records are logged once APS5_DIRECT_MEMORY_MAP_LOG is set");
    Check(text.find("rx: direct memory: sceKernelAllocateDirectMemory address 0x1000 bytes 4096 result 0 (record 1 of 16)\n") == 0 &&
        text.find("(record 16 of 16)\n") != std::string::npos && text.find("record 17") == std::string::npos, "each record names the call, the address, the size, the result and its number");
    text.clear();
    Check(RunChild(CallInstallForLine, text) == 0 && LineCount(text) == 1, "installing prints one line");
    unsigned getter = 0;
    unsigned slots = 0;
    void* object = nullptr;
    void* vtable = nullptr;
    const int parsed = std::sscanf(text.c_str(), "rx: ue allocator: installed layout=\"Unreal Engine 5\" getter=%u slots=%u object=%p vtable=%p", &getter, &slots, &object, &vtable);
    Check(parsed == 4 && getter == 22 && slots == 26 && object != nullptr && vtable != nullptr && static_cast<char*>(object) - static_cast<char*>(vtable) == 0x30000,
        "the install line names the layout, the getter slot, the slot count, the object and the vtable");
}

void CallMallocHuge() {
    static_cast<void>(UeMalloc_nid_no_patch(nullptr, SIZE_MAX / 2, 0));
}

#else

void TestDiagnostics() {}

#endif

#if defined(APS5_RX_GUEST)

struct Call {
    rx::GuestContext context{};
    std::array<std::uint64_t, 64> stack{};

    Call() {
        stack.back() = ReturnMagic;
        context.gpr[rx::Rsp] = reinterpret_cast<std::uint64_t>(stack.data() + stack.size() - 1);
    }

    void SetReturnAddress(std::uint64_t address) { stack.back() = address; }
    std::uint64_t ReturnAddress() const { return stack.back(); }
};

rx::GuestFunction NoLookup(std::uint64_t) { return nullptr; }

Image bridgeImage;
std::uint64_t bridgeBase = 0;

void RegisterBridgeModule() {
    if (bridgeBase == 0) {
        bridgeBase = bridgeImage.Base();
        rx::RegisterGuestModule(&NoLookup, &bridgeBase);
    }
}

void TestBridges() {
    Check(rx::HostLookup(kUeInstallAddress) != nullptr, "the install address is registered as host code");
    Check(rx::HostLookup(ReturnMagic) == nullptr, "an unregistered address is not host code");
    rx::RegisterBridge<&UeMalloc_nid_no_patch>();
    rx::RegisterBridge<&UeTryMalloc_nid_no_patch>();
    rx::RegisterBridge<&UeRealloc_nid_no_patch>();
    rx::RegisterBridge<&UeTryRealloc_nid_no_patch>();
    rx::RegisterBridge<&UeFree_nid_no_patch>();
    rx::RegisterBridge<&UeQuantizeSize_nid_no_patch>();
    rx::RegisterBridge<&UeGetAllocationSize_nid_no_patch>();
    rx::RegisterBridge<&UeTrim_nid_no_patch>();
    rx::RegisterBridge<&UeNothing_nid_no_patch>();
    Check(rx::HostLookup(reinterpret_cast<std::uint64_t>(&UeMalloc_nid_no_patch)) != nullptr, "the slot entry points are registered as host code");
    {
        Call call;
        const std::uint64_t stack = call.context.gpr[rx::Rsp];
        call.context.gpr[rx::Rdi] = 0;
        call.context.gpr[rx::Rsi] = 100;
        call.context.gpr[rx::Rdx] = 0;
        rx::Dispatch(&call.context, ReturnMagic, reinterpret_cast<std::uint64_t>(&UeMalloc_nid_no_patch));
        void* const block = reinterpret_cast<void*>(call.context.gpr[rx::Rax]);
        Check(block != nullptr && call.context.gpr[rx::Rsp] == stack + 8, "a bridged Malloc takes (self, size, alignment) and pops the return address");
        if (block == nullptr) return;
        std::memset(block, 0x21, 100);
        call.context.gpr[rx::Rsp] = stack;
        call.context.gpr[rx::Rdi] = 0;
        call.context.gpr[rx::Rsi] = reinterpret_cast<std::uint64_t>(block);
        call.context.gpr[rx::Rdx] = 200;
        call.context.gpr[rx::Rcx] = 0;
        rx::Dispatch(&call.context, ReturnMagic, reinterpret_cast<std::uint64_t>(&UeRealloc_nid_no_patch));
        void* const grown = reinterpret_cast<void*>(call.context.gpr[rx::Rax]);
        Check(grown != nullptr && static_cast<std::uint8_t*>(grown)[99] == 0x21, "a bridged Realloc takes (self, pointer, size, alignment)");
        std::size_t size = 0;
        call.context.gpr[rx::Rsp] = stack;
        call.context.gpr[rx::Rsi] = reinterpret_cast<std::uint64_t>(grown);
        call.context.gpr[rx::Rdx] = reinterpret_cast<std::uint64_t>(&size);
        rx::Dispatch(&call.context, ReturnMagic, reinterpret_cast<std::uint64_t>(&UeGetAllocationSize_nid_no_patch));
        Check(call.context.gpr[rx::Rax] == 1 && size >= 200, "a bridged GetAllocationSize returns true in rax and stores the size");
        call.context.gpr[rx::Rsp] = stack;
        call.context.gpr[rx::Rsi] = 0;
        rx::Dispatch(&call.context, ReturnMagic, reinterpret_cast<std::uint64_t>(&UeGetAllocationSize_nid_no_patch));
        Check(call.context.gpr[rx::Rax] == 0, "a bridged GetAllocationSize of null returns false in rax");
        call.context.gpr[rx::Rsp] = stack;
        call.context.gpr[rx::Rsi] = SIZE_MAX / 2;
        rx::Dispatch(&call.context, ReturnMagic, reinterpret_cast<std::uint64_t>(&UeTryMalloc_nid_no_patch));
        Check(call.context.gpr[rx::Rax] == 0, "a bridged TryMalloc that cannot be served returns null");
        call.context.gpr[rx::Rsi] = reinterpret_cast<std::uint64_t>(grown);
        for (const std::uint64_t entry : {reinterpret_cast<std::uint64_t>(&UeTrim_nid_no_patch), reinterpret_cast<std::uint64_t>(&UeNothing_nid_no_patch), reinterpret_cast<std::uint64_t>(&UeFree_nid_no_patch)}) {
            call.context.gpr[rx::Rsp] = stack;
            rx::Dispatch(&call.context, ReturnMagic, entry);
        }
        Check(call.context.gpr[rx::Rsp] == stack + 8, "the void slots return");
        Check(ue::OutstandingBlocks() == 0, "the bridged calls leave nothing in use");
    }
    Image& image = bridgeImage;
    const UeSlotLayout* const layout = UeFindSlotLayout(LayoutKey(22));
    if (layout == nullptr) return;
    RegisterBridgeModule();
    image.Build(*layout);
    const std::uint64_t base = bridgeBase;
    void* const object = image.Object();
    Call call;
    const std::uint64_t stack = call.context.gpr[rx::Rsp];
    call.context.gpr[rx::Rdi] = reinterpret_cast<std::uint64_t>(object);
    call.context.gpr[rx::Rsi] = Image::Vtable;
    call.context.gpr[rx::Rdx] = 22;
    call.SetReturnAddress(base + Image::Code);
    rx::Dispatch(&call.context, base + 0x49cfa0, kUeInstallAddress);
    Check(call.context.gpr[rx::Rax] == reinterpret_cast<std::uint64_t>(object) && call.context.gpr[rx::Rsp] == stack + 8, "a bridged install returns the object and pops the return address");
    void** const host = *static_cast<void***>(object);
    Check(host != nullptr && host[6] == reinterpret_cast<void*>(&UeMalloc_nid_no_patch), "the bridged install put the host vtable in the object");
}

#if !defined(_WIN32)

std::uint64_t refusalObject = 0;

void CallInstallUnknownLayout() {
    Call call;
    call.context.gpr[rx::Rdi] = refusalObject;
    call.context.gpr[rx::Rsi] = Image::Vtable;
    call.context.gpr[rx::Rdx] = 21;
    call.SetReturnAddress(bridgeBase + Image::Code);
    rx::Dispatch(&call.context, bridgeBase + Image::Code, kUeInstallAddress);
}

void CallInstallBadGetter() {
    Call call;
    call.context.gpr[rx::Rdi] = refusalObject;
    call.context.gpr[rx::Rsi] = Image::Vtable;
    call.context.gpr[rx::Rdx] = 22;
    call.SetReturnAddress(bridgeBase + Image::Code);
    rx::Dispatch(&call.context, bridgeBase + Image::Code, kUeInstallAddress);
}

#endif

#endif

void TestRefusalsAbort() {
#if !defined(_WIN32)
    Check(ChildAborts("rx: ue allocator: out of memory in Malloc", CallMallocHuge), "Malloc that cannot be served stops the process with a reason");
#endif
#if !defined(_WIN32) && defined(APS5_RX_GUEST)
    const UeSlotLayout* const layout = UeFindSlotLayout(LayoutKey(22));
    if (layout == nullptr) return;
    RegisterBridgeModule();
    bridgeImage.Build(*layout);
    refusalObject = reinterpret_cast<std::uint64_t>(bridgeImage.Object());
    Check(ChildAborts("rx: ue allocator: not installed: the name getter's slot names no layout the host knows", CallInstallUnknownLayout),
        "a bridged install with an unknown layout stops the process with a reason");
    bridgeImage.Build(*layout, Image::GetterForm::WrongName);
    Check(ChildAborts("rx: ue allocator: not installed: the name getter does not reference the allocator's name", CallInstallBadGetter),
        "a bridged install with a bad name getter stops the process with a reason");
#endif
}

}

int main() {
    TestAlignment();
    TestMallocZero();
    TestQuantize();
    TestFreedContent();
    TestRealloc();
    TestTryMallocHuge();
    TestThreads();
    TestInstall();
    TestRefusalsAbort();
    TestDiagnostics();
#if defined(APS5_RX_GUEST)
    TestBridges();
#endif
    std::printf("ue_host_allocator: %d checks, %d failed\n", checks, failures);
    std::fflush(stdout);
    return failures == 0 ? 0 : 1;
}
