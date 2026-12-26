#include "prx/libkernel/UeCommandLine/include/UeCommandLine.hpp"
#include "prx/libkernel/UeAllocator/Diagnostics.hpp"
#include "prx/libc/include/General.hpp"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <unistd.h>

namespace {

// Serves the Unreal command-line file with Nanite turned off (see UeCommandLine.hpp). The path resolution asks for it
// before it looks at the host file, so stat, open and fopen all see the same replacement whatever they are called with.
std::filesystem::path UnrealCommandLineFile(const std::filesystem::path& root) {
    static std::mutex mutex;
    static std::filesystem::path replacement;
    std::lock_guard lock(mutex);
    if (!replacement.empty()) return replacement;
    bool hostHasNoMeshShader = false;
    const char* library = std::getenv("ANYPS5_VULKAN_LIBRARY");
    if (library != nullptr && library[0] != '\0') {
        if (std::FILE* image = std::fopen(library, "rb")) {
            hostHasNoMeshShader = !UeCommandLine::ImageHasMeshTasks(image);
            std::fclose(image);
        }
    }
    const char* keep = std::getenv("APS5_UE_KEEP_NANITE");
    const bool unrealEngine5 = UeInstalledUnrealEngine5();
    const bool inject = UeCommandLine::Inject(unrealEngine5, hostHasNoMeshShader, keep);
    static std::atomic<bool> reported{false};
    if (!reported.exchange(true)) {
        std::fprintf(stderr, "rx: ue command line: unrealEngine5=%d hostMeshShader=%d|%d keep=%d naniteOff=%d\n", unrealEngine5 ? 1 : 0,
            (library != nullptr && library[0] != '\0') ? 1 : 0, hostHasNoMeshShader ? 0 : 1, UeCommandLine::KeepNanite(keep) ? 1 : 0, inject ? 1 : 0);
        std::fflush(stderr);
    }
    if (!inject) return {};
    std::ifstream input(root / "app0" / "uecommandline.txt", std::ios::binary);
    if (!input) return {};
    const std::string original((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    const auto content = UeCommandLine::TurnNaniteOff(original);
    const auto temporary = std::filesystem::temp_directory_path() / ("rx-uecommandline-" + std::to_string(::getpid()) + ".txt");
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output) return {};
        output.write(content.data(), static_cast<std::streamsize>(content.size()));
        if (!output) return {};
    }
    replacement = temporary;
    return replacement;
}

const bool g_unrealCommandLineRegistered = [] {
    AddPathOverride_nid_no_patch(std::string(UeCommandLine::GuestFile).c_str(), &UnrealCommandLineFile);
    return true;
}();

}
