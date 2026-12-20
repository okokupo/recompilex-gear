// Nintendo Switch 2 Pro Controller (Pro Controller 2) over Bluetooth LE, shown to the game as an SDL game controller (Pro2Ble.mm, iOS only).
//
// PadInput starts the transport once SDL's game controller subsystem is up and stops it before SDL's goes away. While it runs it scans for a Pro Controller 2
// in pairing mode (its Sync button held until the player lights sweep), connects, and attaches an SDL virtual game controller whose buttons and axes follow
// the controller's reports, so PadInput opens it as it opens any other controller. Without a controller nothing is attached and no other controller is touched.
//
// RX_PRO2_BLE=0 keeps it off (no Bluetooth client, so no permission prompt). On, the app's Info.plist must carry NSBluetoothAlwaysUsageDescription: without
// it the transport stays off, as the system ends a process at its first Bluetooth scan that has no such line. The transport needs the Bluetooth permission:
// the system asks for it once, and a refusal only leaves the transport off.
#ifndef CORE_LIBS_PRX_LIBSCEVIDEOOUT_PRO2BLE_HPP
#define CORE_LIBS_PRX_LIBSCEVIDEOOUT_PRO2BLE_HPP

#include <cstdlib>
#include <cstring>

namespace Pad {

// Whether the transport is on: RX_PRO2_BLE=0 turns it off, anything else (or nothing) leaves it on
inline bool Pro2BleEnabled() {
    const char* value = std::getenv("RX_PRO2_BLE");
    return value == nullptr || std::strcmp(value, "0") != 0;
}

#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

#if defined(__APPLE__) && TARGET_OS_IOS
// Both take effect on the transport's own queue. Pro2BleStart returns at once; Pro2BleStop returns once the scan is stopped, every controller is let go
// and the virtual game controller is detached, and nothing of the transport runs after it. Pro2BleStart after Pro2BleStop makes a new client.
void Pro2BleStart();
void Pro2BleStop();
#else
inline void Pro2BleStart() {}
inline void Pro2BleStop() {}
#endif

}

#endif
