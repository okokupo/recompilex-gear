#include "prx/libSceAgcDriver/Execution/include/MetalFxUpscaler.hpp"

#include <cstdio>

int main() {
    const auto upscaler = AgcDriver::MetalFxUpscaler::Create(VK_NULL_HANDLE, VK_NULL_HANDLE, nullptr, VK_NULL_HANDLE, VK_NULL_HANDLE);
    std::printf("probe: status=%s reason=%s submits=%s available=%d\n", upscaler->Status(), upscaler->Reason(), upscaler->Submits(),
        upscaler->Available() ? 1 : 0);
    return 0;
}
