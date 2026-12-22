#include "prx/libSceAgc/Shader/include/CreateShader.hpp"

#include <cerrno>
#include <cstdio>
#include <stdexcept>
#include <prx/libc/include/General.hpp>
#include <prx/libc/include/GuestArena.hpp>

#include "SceShaders.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgc/Shader/include/ShaderUtils.hpp"
#include "prx/libSceAgc/Shader/include/ShaderConstants.hpp"

namespace {
constexpr int GRAPHICS5_ERROR_INVALID_ALIGNMENT = static_cast<int>(0x8a6c0002u);
}

extern "C" {

int APS5_VABI sceAgcCreateShader(Shader** dst, void* header, const volatile void* code) {
    constexpr auto fn = __func__;
    if (dst == nullptr) {
        throw std::runtime_error(std::string(fn) + ": dst is null");
    }
    {
        const int savedErrno = errno;
        bool writable = false;
        {
            const GuestArena::HostWrite write(dst, sizeof(*dst));
            writable = write.Open() && GuestWritable_nid_no_patch(dst, sizeof(*dst));
        }
        errno = savedErrno;
        if (!writable) {
            throw std::runtime_error(std::string(fn) + ": dst is not writable");
        }
    }
    if (header == nullptr) {
        throw std::runtime_error(std::string(fn) + ": header is null");
    }
    if (code == nullptr) {
        throw std::runtime_error(std::string(fn) + ": code is null");
    }

    auto* h = static_cast<Shader*>(header);

    if (h->file_header != ShaderRegs::SHADER_FILE_HEADER_MAGIC || h->version != ShaderRegs::SHADER_VERSION) {
        APS5_LOG_ERR("%s: invalid shader header 0x%x or version %u", fn, static_cast<unsigned>(h->file_header), static_cast<unsigned>(h->version));
        return ShaderRegs::GRAPHICS5_ERROR_INVALID_SHADER_PROGRAM;
    }
    const auto base = reinterpret_cast<std::uint64_t>(code);
    if ((base & ShaderRegs::SHADER_BASE_ALIGN_MASK) != 0 || h->shader_size == 0 || (h->shader_size & 3u) != 0) {
        APS5_LOG_ERR("%s: invalid shader code address 0x%llx or size 0x%x", fn, static_cast<unsigned long long>(base), static_cast<unsigned>(h->shader_size));
        return GRAPHICS5_ERROR_INVALID_ALIGNMENT;
    }
    std::uint32_t programOffset = 0;
    (void)GetProgramAddressRegisterOffset(h->type, programOffset);

    const auto previousBase = reinterpret_cast<std::uint64_t>(h->code);
    if (previousBase == 0) {
        ResolveRelativePtr(h->cx_registers);
        ResolveRelativePtr(h->sh_registers);
        ResolveRelativePtr(h->user_data);
        ResolveRelativePtr(h->specials);
        ResolveRelativePtr(h->input_semantics);
        ResolveRelativePtr(h->output_semantics);

        if (h->user_data != nullptr) {
            ResolveRelativePtr(h->user_data->direct_resource_offset);
            ResolveRelativePtr(h->user_data->sharp_resource_offset[0]);
            ResolveRelativePtr(h->user_data->sharp_resource_offset[1]);
            ResolveRelativePtr(h->user_data->sharp_resource_offset[2]);
            ResolveRelativePtr(h->user_data->sharp_resource_offset[3]);
        }
    }

    h->code = code;

    int result = PatchProgramAddressRegister(h->sh_registers, h->num_sh_registers, h->type, base, previousBase);
    if (result != 0) {
        return result;
    }

    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(dst, &h, sizeof(h));
    errno = savedErrno;
    if (!copied) {
        throw std::runtime_error(std::string(fn) + ": failed to copy dst pointer");
    }
    AgcDriverRegisterShader_nid_postfix(h);
    return 0;
}

}
