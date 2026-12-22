#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libSceAgc/Shader/include/CreateShader.hpp"
#include "prx/libSceAgc/Shader/include/ShaderConstants.hpp"
#include "SceTypes.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>

static void Require(bool value) {
    if (!value) std::abort();
}

template <typename Call>
static bool Throws(Call&& call) {
    try {
        call();
        return false;
    } catch (...) {
        return true;
    }
}

static void CheckLocinfoFallback() {
    GuestLocale::LocinfoStorage locinfo;
    std::memset(&locinfo, 0x5a, sizeof(locinfo));
    Require(!Throws([&] { _ZNSt8_LocinfoC1EPKc_nid_postfix(&locinfo, "en_US.UTF-8"); }));
    const GuestLocale::LocinfoStorage empty{};
    Require(std::memcmp(&locinfo, &empty, sizeof(locinfo)) == 0);
    _ZNSt8_LocinfoD1Ev_nid_postfix(&locinfo);
    Require(Throws([&] { _ZNSt8_LocinfoC1EPKc_nid_postfix(&locinfo, nullptr); }));
    Require(Throws([&] { _ZNSt8_LocinfoC1EPKc_nid_postfix(nullptr, "C"); }));
}

static void CheckCreateShaderRejectsBadHeader() {
    alignas(16) std::uint8_t header[sizeof(Shader)]{};
    alignas(4096) std::uint8_t code[4096]{};
    Shader* dst = reinterpret_cast<Shader*>(0x1234);
    int result = 0;
    Require(!Throws([&] { result = sceAgcCreateShader(&dst, header, code); }));
    Require(result == ShaderRegs::GRAPHICS5_ERROR_INVALID_SHADER_PROGRAM);
    Require(dst == reinterpret_cast<Shader*>(0x1234));
}

static void CheckFixedDirectMapFailureIsAnError() {
    constexpr std::size_t bytes = 2u * 1024u * 1024u;
    std::int64_t phys = -1;
    Require(sceKernelAllocateDirectMemory(0, 0, bytes, 0x10000, 0x0c, &phys) == 0);
    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, bytes, 0x3, 0, phys, 0x10000) == 0 && mapped != nullptr);
    void* fixed = reinterpret_cast<void*>(0x00000f0000000000ull);
    int result = 0;
    Require(!Throws([&] { result = sceKernelMapDirectMemory(&fixed, bytes, 0x3, 0x10, phys, 0x10000); }));
    Require(result == SCE_KERNEL_ERROR_EINVAL || result == SCE_KERNEL_ERROR_ENOMEM || result == SCE_KERNEL_ERROR_EACCES);
    Require(sceKernelReleaseDirectMemory(phys, bytes) == 0);
}

int main() {
    CheckLocinfoFallback();
    CheckCreateShaderRejectsBadHeader();
    CheckFixedDirectMapFailureIsAnError();
    return 0;
}
