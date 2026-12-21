#ifndef CORE_LIBS_PRX_LIBSCEVIDEOOUT_PRO2BLE_HPP
#define CORE_LIBS_PRX_LIBSCEVIDEOOUT_PRO2BLE_HPP

#include <cstdlib>
#include <cstring>

namespace Pad {

inline bool Pro2BleEnabled() {
    const char* value = std::getenv("RX_PRO2_BLE");
    return value == nullptr || std::strcmp(value, "0") != 0;
}

#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

#if defined(__APPLE__) && TARGET_OS_IOS
void Pro2BleStart();
void Pro2BleStop();
#else
inline void Pro2BleStart() {}
inline void Pro2BleStop() {}
#endif

}

#endif
