#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_METALFXUPSCALER_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_METALFXUPSCALER_HPP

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
    MetalFxUpscaler();
    ~MetalFxUpscaler();
    MetalFxUpscaler(const MetalFxUpscaler&) = delete;
    MetalFxUpscaler& operator=(const MetalFxUpscaler&) = delete;

    bool Ready() const noexcept { return support.scaler; }
    const MetalFxSupport& Support() const noexcept { return support; }
    const char* Status() const noexcept { return status; }

private:
    struct Impl;
    MetalFxSupport support;
    const char* status = "not probed";
    std::unique_ptr<Impl> impl;
};

}

#endif
