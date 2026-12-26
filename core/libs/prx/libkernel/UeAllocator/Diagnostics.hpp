#ifndef CORE_LIBS_PRX_LIBKERNEL_UEALLOCATOR_DIAGNOSTICS_HPP
#define CORE_LIBS_PRX_LIBKERNEL_UEALLOCATOR_DIAGNOSTICS_HPP

#include <cstddef>
#include <cstdint>
#include <string_view>

void UeReportInstalled(std::string_view layoutName, std::uint32_t getter, std::uint32_t slots, const void* object, const void* vtable);
// Whether the layout the UE allocator installed is an Unreal Engine 5 one (it is read before the game reads its command line).
bool UeInstalledUnrealEngine5();
void UeReportDirectMemory(const char* name, std::uint64_t address, std::size_t bytes, std::int64_t result);

#endif
