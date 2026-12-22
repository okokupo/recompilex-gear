#ifndef CORE_LIBS_PRX_LIBSCEVIDEOOUT_INCLUDE_PADMAPPINGSTATUS_HPP
#define CORE_LIBS_PRX_LIBSCEVIDEOOUT_INCLUDE_PADMAPPINGSTATUS_HPP

#include <cstdint>
#include <cstring>
#include <mutex>

namespace PadMappingStatus {

inline constexpr std::size_t Slots = 4;
inline constexpr std::size_t NameBytes = 64;
inline constexpr std::size_t KeyBytes = 16;

struct Snapshot {
    std::uint32_t connected = 0;
    std::uint32_t paddles[Slots]{};
    char names[Slots][NameBytes]{};
    std::int32_t pressSlot = -1;
    char pressKey[KeyBytes]{};
    std::uint64_t presses = 0;
};

inline void CopyText(char* destination, std::size_t capacity, const char* text) {
    if (capacity == 0) return;
    std::size_t size = 0;
    if (text != nullptr) {
        while (text[size] != '\0') {
            const auto lead = static_cast<unsigned char>(text[size]);
            std::size_t length = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
            for (std::size_t index = 1; index < length; ++index) {
                if (text[size + index] == '\0' || (static_cast<unsigned char>(text[size + index]) & 0xC0) != 0x80) length = 1;
            }
            if (size + length + 1 > capacity) break;
            for (std::size_t index = 0; index < length; ++index) destination[size + index] = text[size + index];
            size += length;
        }
    }
    destination[size] = '\0';
}

class Registry {
public:
    void Connect(std::size_t slot, std::uint32_t paddles, const char* name) {
        if (slot >= Slots) return;
        std::lock_guard lock(mutex_);
        snapshot_.connected |= Bit(slot);
        snapshot_.paddles[slot] = paddles & 0xFu;
        CopyText(snapshot_.names[slot], NameBytes, name);
    }

    void Disconnect(std::size_t slot) {
        if (slot >= Slots) return;
        std::lock_guard lock(mutex_);
        snapshot_.connected &= ~Bit(slot);
        snapshot_.paddles[slot] = 0;
        snapshot_.names[slot][0] = '\0';
    }

    void Press(std::size_t slot, const char* key) {
        if (slot >= Slots) return;
        std::lock_guard lock(mutex_);
        snapshot_.pressSlot = static_cast<std::int32_t>(slot);
        CopyText(snapshot_.pressKey, KeyBytes, key);
        ++snapshot_.presses;
    }

    Snapshot Read() const {
        std::lock_guard lock(mutex_);
        return snapshot_;
    }

private:
    static constexpr std::uint32_t Bit(std::size_t slot) { return static_cast<std::uint32_t>(1) << slot; }
    mutable std::mutex mutex_;
    Snapshot snapshot_{};
};

}

extern "C" void PadMappingStatus_nid_no_patch(PadMappingStatus::Snapshot* snapshot);

#endif
