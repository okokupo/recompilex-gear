#pragma once

#include "prx/libSceAgcDriver/Graphics/include/SnapshotDiagnostic.hpp"
#include <vulkan/vulkan_core.h>
#include <array>
#include <span>

namespace AgcDriver::Graphics::SnapshotDiagnostic {

inline bool SampleFrame(Word frame) {
    return frame != 0 && (frame <= 8 || (frame <= 2048 && (frame & (frame - 1)) == 0));
}

inline bool Supported(VkFormat fmt) {
    return fmt == VK_FORMAT_R8G8B8A8_UNORM || fmt == VK_FORMAT_B8G8R8A8_UNORM ||
           fmt == VK_FORMAT_R8G8B8A8_SRGB || fmt == VK_FORMAT_B8G8R8A8_SRGB;
}

inline std::array<VkBufferImageCopy, 5> Locations(unsigned w, unsigned h, unsigned layer, unsigned offset) {
    std::array<VkBufferImageCopy, 5> result{};
    for (unsigned i = 0; i != 5; ++i) {
        auto& item = result[i];
        item.bufferOffset = offset + 4 * i;
        item.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, layer, 1};
        item.imageOffset = {int(i == 0 ? w / 2 : (i - 1) % 2 * (w - 1)), int(i == 0 ? h / 2 : (i - 1) / 2 * (h - 1)), 0};
        item.imageExtent = {1, 1, 1};
    }
    return result;
}

struct Pixels {
    Word frame = 0;
    const char* pass = "unknown";
    VkFormat source = VK_FORMAT_UNDEFINED, finalImage = VK_FORMAT_UNDEFINED;

    void Report(std::span<const std::byte> bytes) const noexcept {
        if (bytes.size() < 52) return;
        for (unsigned side = 0; side < 2; ++side) {
            const auto fmt = side ? finalImage : source;
            const auto* name = side ? "final" : "source";
            if (!Supported(fmt)) {
                Note(Event::Pixels, "pixels frame=%llu side=%s pass=%s unavailable=1", frame, name, pass);
                continue;
            }
            const bool bgra = fmt == VK_FORMAT_B8G8R8A8_UNORM || fmt == VK_FORMAT_B8G8R8A8_SRGB;
            unsigned center[4]{}, corners[4]{};
            for (unsigned i = 0; i < 5; ++i) {
                for (unsigned c = 0; c < 4; ++c) {
                    const auto channel = bgra && c % 2 == 0 ? 2 - c : c;
                    (i ? corners : center)[c] += unsigned(bytes[side * 32 + i * 4 + channel]);
                }
            }
            Note(Event::Pixels, "pixels frame=%llu side=%s pass=%s format=%d centerRGBA=%u,%u,%u,%u cornerMeanRGBA=%u,%u,%u,%u", frame, name, pass, int(fmt), center[0], center[1], center[2], center[3], corners[0]/4, corners[1]/4, corners[2]/4, corners[3]/4);
        }
    }
};

}
