#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_METALFXAREA_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_METALFXAREA_HPP

#include "prx/libSceAgcDriver/Execution/include/AspectFit.hpp"

namespace AgcDriver {

struct MetalFxArea {
    AspectFitSize scaled;
    AspectFitRect area;
};

inline MetalFxArea MetalFxPresentationArea(PresentationAspect aspect, std::uint32_t width, std::uint32_t height, std::uint32_t drawableWidth, std::uint32_t drawableHeight) {
    const auto area = ComputePresentationRect(aspect, width, height, drawableWidth, drawableHeight);
    return MetalFxArea{AspectFitSize{area.width, area.height}, area};
}

inline MetalFxArea MetalFxPresentationArea(std::uint32_t width, std::uint32_t height, std::uint32_t drawableWidth, std::uint32_t drawableHeight) {
    const auto area = ComputePresentationRect_nid_postfix(width, height, drawableWidth, drawableHeight);
    return MetalFxArea{AspectFitSize{area.width, area.height}, area};
}

}

#endif
