#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_METALFXUPSCALER_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_METALFXUPSCALER_HPP

#include <vulkan/vulkan.h>
#include <cstdint>
#include <memory>

namespace AgcDriver {

struct MetalFxSupport {
    bool metal3Scaler = false;
    bool metal4Scaler = false;
    bool compiler = false;
    bool queue = false;
    bool scaler = false;
    std::uint32_t colorTextureUsage = 0;
    std::uint32_t outputTextureUsage = 0;
};

class MetalFxUpscaler {
public:
    static std::unique_ptr<MetalFxUpscaler> Create(VkDevice device, VkInstance instance, PFN_vkGetInstanceProcAddr instanceProc, VkQueue queue, VkSemaphore timeline) noexcept;
    ~MetalFxUpscaler();
    MetalFxUpscaler(const MetalFxUpscaler&) = delete;
    MetalFxUpscaler& operator=(const MetalFxUpscaler&) = delete;

    bool Ready() const noexcept { return support.scaler; }
    const MetalFxSupport& Support() const noexcept { return support; }
    const char* Status() const noexcept { return status; }
    bool Available() const noexcept { return available; }
    const char* Reason() const noexcept { return reason; }
    const char* Submits() const noexcept { return submits; }
    bool Select(VkImage stage, std::uint32_t contentWidth, std::uint32_t contentHeight, VkImage destination, std::uint32_t outputWidth, std::uint32_t outputHeight) noexcept;
    bool Submit(std::uint64_t readyValue, std::uint64_t doneValue) noexcept;
    void Invalidate() noexcept;

private:
    struct Impl;
    MetalFxSupport support;
    const char* status = "not probed";
    std::unique_ptr<Impl> impl;
    bool available = false;
    const char* reason = "not probed";
    const char* submits = "unknown";

    explicit MetalFxUpscaler(std::unique_ptr<Impl> implementation) noexcept;
};

}

#endif
