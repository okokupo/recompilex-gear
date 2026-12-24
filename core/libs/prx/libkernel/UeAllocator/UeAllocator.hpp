#ifndef CORE_LIBS_PRX_LIBKERNEL_UEALLOCATOR_UEALLOCATOR_HPP
#define CORE_LIBS_PRX_LIBKERNEL_UEALLOCATOR_UEALLOCATOR_HPP

#include "prx/libkernel/UeAllocator/UeAllocatorBackend.hpp"
#include "prx/libkernel/UeAllocator/include/UeSlotLayouts.hpp"

#include <cstddef>
#include <cstdint>

namespace ue {

enum class InstallError { None, NoImage, UnknownLayout, BadLayout, TooManySlots, UnreadableVtable, EmptySlot, BadNameGetter, UnwritableObject };

constexpr std::size_t FreedKeepBytes = 32 << 10;

std::size_t AlignmentOf(std::size_t size, std::uint32_t alignment) noexcept;
const char* Describe(InstallError error) noexcept;
std::size_t OutstandingBytes() noexcept;
std::uint64_t OutstandingBlocks() noexcept;
std::uint64_t HeldBlocks() noexcept;

void* TryMalloc(std::size_t size, std::uint32_t alignment);
void* TryRealloc(void* pointer, std::size_t size, std::uint32_t alignment);
bool AllocationSize(const void* pointer, std::size_t& size);
void Free(void* pointer);
std::size_t QuantizeSize(std::size_t size);
void DrainThread();

InstallError Install(void* self, std::uint64_t imageBase, std::uint32_t vtableImageOffset, const UeSlotLayout& layout);
InstallError Install(void* self, std::uint64_t imageBase, std::uint32_t vtableImageOffset, std::uint32_t layoutKey);
[[noreturn]] void Refuse(InstallError error, const void* self, std::uint32_t vtableImageOffset, std::uint32_t layoutKey);

}

#endif
