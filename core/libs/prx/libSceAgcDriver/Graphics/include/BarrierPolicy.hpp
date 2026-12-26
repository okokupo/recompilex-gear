#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_BARRIERPOLICY_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_BARRIERPOLICY_HPP

#include <cstdlib>
#include <cstring>

namespace AgcDriver::BarrierPolicy {

// Redundant barriers are recorded (false) unless APS5_MERGE_BARRIERS asks to merge them; a present
// APS5_FULL_BARRIERS or APS5_NO_BARRIER_ELISION records every barrier whatever APS5_MERGE_BARRIERS says.
inline bool Decide(const char* merge, const char* fullBarriers, const char* noElision) noexcept {
    if (fullBarriers != nullptr || noElision != nullptr) return false;
    return merge != nullptr && merge[0] != '\0' && std::strcmp(merge, "0") != 0;
}

inline bool Merge() noexcept {
    static const bool merge = Decide(std::getenv("APS5_MERGE_BARRIERS"), std::getenv("APS5_FULL_BARRIERS"), std::getenv("APS5_NO_BARRIER_ELISION"));
    return merge;
}

}

#endif
