#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_PRESENTSIGNALS_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_PRESENTSIGNALS_HPP

#include <cstdint>

namespace AgcDriver {

struct PresentSignals {
    std::uint64_t values[2]{};
    std::uint32_t count = 1;
};

constexpr PresentSignals PresentSignalValues(bool metalfxFrame, std::uint64_t metalfxReady) noexcept {
    PresentSignals signals;
    if (metalfxFrame) {
        signals.values[1] = metalfxReady;
        signals.count = 2;
    }
    return signals;
}

}

#endif
