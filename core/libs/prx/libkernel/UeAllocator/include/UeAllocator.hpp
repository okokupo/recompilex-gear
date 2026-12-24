#ifndef CORE_LIBS_PRX_LIBKERNEL_UEALLOCATOR_INCLUDE_UEALLOCATOR_HPP
#define CORE_LIBS_PRX_LIBKERNEL_UEALLOCATOR_INCLUDE_UEALLOCATOR_HPP

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/UeAllocator/include/UeSlotLayouts.hpp"

#include <cstddef>
#include <cstdint>

inline constexpr std::uint64_t kUeInstallAddress = 0x0000700000000000ull;

extern "C" {
void* APS5_VABI UeInstall_nid_no_patch(void* self, std::uint32_t vtableImageOffset, std::uint32_t layoutKey);
void* APS5_VABI UeMalloc_nid_no_patch(void* self, std::size_t size, std::uint32_t alignment);
void* APS5_VABI UeTryMalloc_nid_no_patch(void* self, std::size_t size, std::uint32_t alignment);
void* APS5_VABI UeRealloc_nid_no_patch(void* self, void* pointer, std::size_t size, std::uint32_t alignment);
void* APS5_VABI UeTryRealloc_nid_no_patch(void* self, void* pointer, std::size_t size, std::uint32_t alignment);
void APS5_VABI UeFree_nid_no_patch(void* self, void* pointer);
std::size_t APS5_VABI UeQuantizeSize_nid_no_patch(void* self, std::size_t size, std::uint32_t alignment);
bool APS5_VABI UeGetAllocationSize_nid_no_patch(void* self, void* pointer, std::size_t* sizeOut);
void APS5_VABI UeTrim_nid_no_patch(void* self);
void APS5_VABI UeNothing_nid_no_patch(void* self);
}

#endif
