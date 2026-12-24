// Adapted from nxnative commit c7c4b992b1e3de9364725d9d3d93e00f35da1ee8: dm/host/hle_uemalloc.c (the slot layouts k_lay) and dm/tools/ue_malloc.py (their names).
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
#ifndef CORE_LIBS_PRX_LIBKERNEL_UEALLOCATOR_INCLUDE_UESLOTLAYOUTS_HPP
#define CORE_LIBS_PRX_LIBKERNEL_UEALLOCATOR_INCLUDE_UESLOTLAYOUTS_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

struct UeSlotLayout {
    std::uint32_t nameSlot;
    std::uint32_t nslot;
    std::uint32_t malloc;
    std::uint32_t tryMalloc;
    std::uint32_t realloc;
    std::uint32_t tryRealloc;
    std::uint32_t free;
    std::uint32_t quantize;
    std::uint32_t getSize;
    std::array<std::uint32_t, 3> trim;
    std::array<std::uint32_t, 5> nothing;
};

inline constexpr std::uint32_t UeSlotCapacity = 32;

inline constexpr UeSlotLayout UeSlotLayouts[] = {
    {17, 18, 3, 0, 4, 0, 5, 6, 7, {8, 10, 0}, {9, 14, 0, 0, 0}},
    {19, 21, 3, 4, 5, 6, 7, 8, 9, {10, 12, 0}, {11, 16, 0, 0, 0}},
    {22, 26, 6, 7, 8, 9, 10, 11, 12, {13, 15, 0}, {14, 19, 0, 0, 0}},
    {23, 25, 3, 4, 5, 6, 7, 8, 9, {12, 13, 16}, {14, 15, 0, 0, 0}},
    {26, 32, 6, 7, 8, 9, 10, 13, 14, {15, 19, 0}, {16, 17, 18, 23, 0}},
};

inline constexpr std::string_view UeSlotLayoutNames[] = {
    "Unreal Engine 4.24",
    "Unreal Engine 4.26 / 4.27",
    "Unreal Engine 5",
    "Unreal Engine 4.27 with async trim",
    "Unreal Engine 5.5 / 5.6",
};

inline constexpr char16_t UeAllocatorName[] = u"Binned3";
inline constexpr char UeAllocatorNarrowName[] = "Binned3";

static_assert(std::size(UeSlotLayouts) == std::size(UeSlotLayoutNames));
static_assert([] {
    const auto valid = [](const UeSlotLayout& layout) {
        const auto inside = [&layout](std::uint32_t slot) { return slot != 0 && slot < layout.nslot; };
        const auto list = [&inside](const auto& slots) {
            bool ended = false;
            for (const std::uint32_t slot : slots) {
                if (slot == 0) ended = true;
                else if (ended || !inside(slot)) return false;
            }
            return true;
        };
        const auto distinct = [](const auto& slots, std::uint32_t skip) {
            for (std::size_t first = 0; first < slots.size(); ++first) {
                if (slots[first] == 0 || slots[first] == skip) continue;
                for (std::size_t second = first + 1; second < slots.size(); ++second) {
                    if (slots[second] == slots[first]) return false;
                }
            }
            return true;
        };
        if (layout.nameSlot == 0 || layout.nameSlot >= layout.nslot || layout.nslot > UeSlotCapacity) return false;
        if (!inside(layout.malloc) || !inside(layout.realloc) || !inside(layout.free) || !inside(layout.quantize) || !inside(layout.getSize)) return false;
        if (layout.tryMalloc != 0 && !inside(layout.tryMalloc)) return false;
        if (layout.tryRealloc != 0 && !inside(layout.tryRealloc)) return false;
        if (!list(layout.trim) || !list(layout.nothing)) return false;
        if (!distinct(layout.trim, 0) || !distinct(layout.nothing, 0)) return false;
        std::array<std::uint32_t, 12> filled{layout.nameSlot, layout.malloc, layout.tryMalloc, layout.tryRealloc, layout.realloc, layout.free, layout.quantize, layout.getSize,
            layout.trim[0], layout.trim[1], layout.trim[2], layout.nothing[0]};
        return distinct(filled, 0);
    };
    for (std::size_t index = 0; index < std::size(UeSlotLayouts); ++index) {
        if (!valid(UeSlotLayouts[index])) return false;
        if (index != 0 && UeSlotLayouts[index - 1].nameSlot >= UeSlotLayouts[index].nameSlot) return false;
    }
    return true;
}());

constexpr const UeSlotLayout* UeFindSlotLayout(std::uint32_t nameSlot) noexcept {
    for (const UeSlotLayout& layout : UeSlotLayouts) {
        if (layout.nameSlot == nameSlot) return &layout;
    }
    return nullptr;
}

constexpr std::string_view UeSlotLayoutName(const UeSlotLayout& layout) noexcept {
    for (std::size_t index = 0; index < std::size(UeSlotLayouts); ++index) {
        if (&UeSlotLayouts[index] == &layout) return UeSlotLayoutNames[index];
    }
    return {};
}

#endif
