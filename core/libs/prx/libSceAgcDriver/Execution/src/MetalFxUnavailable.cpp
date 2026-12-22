#include "prx/libSceAgcDriver/Execution/include/MetalFxUpscaler.hpp"

namespace AgcDriver {

struct MetalFxUpscaler::Impl {};

MetalFxUpscaler::MetalFxUpscaler(std::unique_ptr<Impl> implementation) noexcept : impl(std::move(implementation)) {}

MetalFxUpscaler::~MetalFxUpscaler() = default;

std::unique_ptr<MetalFxUpscaler> MetalFxUpscaler::Create(VkDevice, VkInstance, PFN_vkGetInstanceProcAddr, VkQueue, VkSemaphore) noexcept {
    auto upscaler = std::unique_ptr<MetalFxUpscaler>(new MetalFxUpscaler(std::make_unique<Impl>()));
    upscaler->status = "not an Apple build";
    upscaler->reason = upscaler->status;
    return upscaler;
}

bool MetalFxUpscaler::Select(VkImage, std::uint32_t, std::uint32_t, VkImage, std::uint32_t, std::uint32_t) noexcept {
    return false;
}

bool MetalFxUpscaler::Submit(std::uint64_t, std::uint64_t) noexcept {
    return false;
}

void MetalFxUpscaler::Invalidate() noexcept {}

}
