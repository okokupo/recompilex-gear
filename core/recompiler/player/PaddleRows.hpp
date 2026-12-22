#pragma once

#include "InputProfile.hpp"
#include "../../libs/prx/libSceVideoOut/include/PadMappingStatus.hpp"
#include <string>

namespace rx::player {

using ReadPadMappingStatus = void (*)(PadMappingStatus::Snapshot*);

inline constexpr std::size_t NoControllerButton = ControllerButtons.size();

inline bool IsPaddle(std::size_t index) {
    return index >= ControllerButtonIndex("paddle1") && index <= ControllerButtonIndex("paddle4");
}

inline int FollowedSlot(const PadMappingStatus::Snapshot& status) {
    if (status.pressSlot >= 0 && status.pressSlot < static_cast<int>(PadMappingStatus::Slots) && (status.connected >> status.pressSlot & 1u) != 0) return status.pressSlot;
    for (std::size_t slot = 0; slot < PadMappingStatus::Slots; ++slot)
        if ((status.connected >> slot & 1u) != 0) return static_cast<int>(slot);
    return -1;
}

struct PaddlePage {
    int slot = -1;
    std::uint32_t paddles = 0;
    std::string_view name;
};

inline PaddlePage PaddlePageOf(const PadMappingStatus::Snapshot& status) {
    PaddlePage page;
    page.slot = FollowedSlot(status);
    if (page.slot >= 0) {
        page.paddles = status.paddles[static_cast<std::size_t>(page.slot)];
        page.name = status.names[static_cast<std::size_t>(page.slot)];
    }
    return page;
}

inline bool PaddleOperable(const PaddlePage& page, std::size_t index) {
    if (page.slot < 0 || !IsPaddle(index)) return false;
    return (page.paddles >> (index - ControllerButtonIndex("paddle1")) & 1u) != 0;
}

inline bool RowGreyed(const PaddlePage& page, std::size_t index) {
    return IsPaddle(index) && !PaddleOperable(page, index);
}

inline bool SameControllers(const PadMappingStatus::Snapshot& left, const PadMappingStatus::Snapshot& right) {
    if (left.connected != right.connected) return false;
    for (std::size_t slot = 0; slot < PadMappingStatus::Slots; ++slot) {
        if (left.paddles[slot] != right.paddles[slot]) return false;
        if (std::string_view(left.names[slot]) != std::string_view(right.names[slot])) return false;
    }
    return true;
}

inline bool SamePage(const PadMappingStatus::Snapshot& left, const PadMappingStatus::Snapshot& right) {
    return FollowedSlot(left) == FollowedSlot(right) && SameControllers(left, right);
}

inline std::size_t PressedButton(const PadMappingStatus::Snapshot& status) {
    const auto index = ControllerButtonIndex(status.pressKey);
    return index < ControllerButtons.size() ? index : NoControllerButton;
}

inline std::string PaddleNames(std::uint32_t paddles) {
    std::string text;
    for (std::size_t number = 0; number < 4; ++number) {
        if ((paddles >> number & 1u) == 0) continue;
        if (!text.empty()) text.append("、");
        text.append("背键 ").append(std::to_string(number + 1));
    }
    return text;
}

inline unsigned ConnectedControllers(const PadMappingStatus::Snapshot& status) {
    return static_cast<unsigned>(std::popcount(status.connected));
}

}
