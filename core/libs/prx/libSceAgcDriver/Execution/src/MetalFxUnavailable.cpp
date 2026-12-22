#include "prx/libSceAgcDriver/Execution/include/MetalFxUpscaler.hpp"

namespace AgcDriver {

struct MetalFxUpscaler::Impl {};

MetalFxUpscaler::MetalFxUpscaler() : impl(std::make_unique<Impl>()) {
    status = "not an Apple build";
}

MetalFxUpscaler::~MetalFxUpscaler() = default;

}
