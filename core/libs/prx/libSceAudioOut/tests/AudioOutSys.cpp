#include "prx/libSceAudioOut/include/AudioOut.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <vector>

static constexpr int SYSTEM_USER = 0xFF;
static constexpr int ERROR_INVALID_PORT = static_cast<int>(0x80260003);
static constexpr int ERROR_UNSUPPORTED_VALUE = static_cast<int>(0x8026000C);

static bool failed = false;

static void Require(bool condition, const char* what) {
    if (!condition) {
        std::fprintf(stderr, "failed: %s\n", what);
        failed = true;
    }
}

int main() {
    Require(sceAudioOutSysOpen(SYSTEM_USER, 0) == ERROR_UNSUPPORTED_VALUE, "mode 0 is refused: linear PCM opens through the Ex path");
    Require(sceAudioOutSysOpen(SYSTEM_USER, 6) == ERROR_UNSUPPORTED_VALUE, "mode 6 is refused");

    const int truehd = sceAudioOutSysOpen(SYSTEM_USER, 5);
    Require(truehd > 0, "mode 5 opens a TrueHD MAT port");
    const std::vector<std::int16_t> grain(1024 * 8, 0x1234);
    Require(sceAudioOutOutput(truehd, grain.data()) == 1024, "a mode 5 port takes 1024 eight-channel frames");
    Require(sceAudioOutOutput(truehd, nullptr) == 1024, "a mode 5 port drains");

    const int second = sceAudioOutSysOpen(SYSTEM_USER, 5);
    Require(second > 0 && second != truehd, "a second mode 5 port opens");

    Require(sceAudioOutSysConfigureOutput(1, 0, 5, 1, 0) == 0, "the HDMI MAT switch is accepted");
    Require(sceAudioOutSysConfigureOutput(0, 0, 5, 1, 0) == ERROR_UNSUPPORTED_VALUE, "another output type is refused");
    Require(sceAudioOutSysConfigureOutput(1, 1, 5, 1, 0) == ERROR_UNSUPPORTED_VALUE, "nonzero flags are refused");
    Require(sceAudioOutSysConfigureOutput(1, 0, 4, 1, 0) == ERROR_UNSUPPORTED_VALUE, "another mode is refused");
    Require(sceAudioOutSysConfigureOutput(1, 0, 5, 2, 0) == ERROR_UNSUPPORTED_VALUE, "another target is refused");

    int mainOutput = -1;
    Require((mainOutput = sceAudioOutSetMainOutput()) == 0, "sceAudioOutSetMainOutput returns 0");

    Require(sceAudioOutSysClose(truehd) == 0, "close the first Sys port");
    Require(sceAudioOutSysClose(truehd) == ERROR_INVALID_PORT, "a closed Sys port is refused");
    const int ex = sceAudioOutExOpen(SYSTEM_USER, 0);
    Require(ex > 0, "an Ex port opens");
    Require(sceAudioOutSysClose(ex) == ERROR_INVALID_PORT, "an Ex port is not a Sys port");
    const int standard = sceAudioOutOpen(SYSTEM_USER, 0, 0, 256, 48000, 1);
    Require(standard > 0, "a standard port opens");
    Require(sceAudioOutSysClose(standard) == ERROR_INVALID_PORT, "a standard port is not a Sys port");
    Require(sceAudioOutClose(standard) == 0, "close standard port");
    Require(sceAudioOutClose(0) == -2144993277, "handle 0 returns invalid handle");
    Require(sceAudioOutSysClose(0) == ERROR_INVALID_PORT, "handle 0 is not a Sys port");
    Require(sceAudioOutSysClose(1000) == ERROR_INVALID_PORT, "an out-of-range handle is not a Sys port");
    Require(sceAudioOutSysClose(second) == 0, "close the second Sys port");
    const int third = sceAudioOutSysOpen(SYSTEM_USER, 5);
    Require(third > 0, "a third mode 5 port opens");
    Require(sceAudioOutClose(third) == 0, "close Sys port with regular close");
    Require(sceAudioOutSysClose(third) == ERROR_INVALID_PORT, "a closed Sys port is refused");
    Require(sceAudioOutClose(third) == -2144993277, "closed handle returns invalid handle");
    return failed ? 1 : 0;
}
