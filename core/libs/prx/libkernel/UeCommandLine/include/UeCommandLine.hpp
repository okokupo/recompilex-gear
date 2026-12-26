#ifndef CORE_LIBS_PRX_LIBKERNEL_UECOMMANDLINE_INCLUDE_UECOMMANDLINE_HPP
#define CORE_LIBS_PRX_LIBKERNEL_UECOMMANDLINE_INCLUDE_UECOMMANDLINE_HPP

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>

// The command line a packaged Unreal game reads at start, and the arguments that turn Nanite off.
namespace UeCommandLine {

// LaunchEngineLoop.cpp: "Using command-line arguments from /app0/uecommandline.txt!".
inline constexpr std::string_view GuestFile = "/app0/uecommandline.txt";

// Three ways UE5 takes a console variable: on the command line, and through the two Engine.ini sections the console
// manager reads ([ConsoleVariables], and the older [SystemSettings]), each set with the -ini: command-line override.
inline constexpr std::string_view NaniteOff = "-r.Nanite=0 -ini:Engine:[SystemSettings]:r.Nanite=0 -ini:Engine:[ConsoleVariables]:r.Nanite=0";

// The entry point a Vulkan library exports when it implements VK_EXT_mesh_shader.
inline constexpr std::string_view MeshTasksEntry = "vkCmdDrawMeshTasksEXT";

inline bool IsUnrealCommandLineFile(std::string_view guestPath) noexcept {
    if (guestPath.size() != GuestFile.size()) return false;
    const auto fold = [](char value) { return value >= 'A' && value <= 'Z' ? static_cast<char>(value + ('a' - 'A')) : value; };
    for (std::size_t i = 0; i < guestPath.size(); ++i) {
        if (fold(guestPath[i]) != fold(GuestFile[i])) return false;
    }
    return true;
}

inline bool KeepNanite(const char* keep) noexcept {
    return keep != nullptr && keep[0] != '\0' && std::strcmp(keep, "0") != 0;
}

// r29 holds the UE5 command line constant across Vulkan libraries. KEEP always wins.
inline bool Inject(bool identifiedAsUnrealEngine5, bool hostHasNoMeshShader, const char* keep) noexcept {
    (void)hostHasNoMeshShader; // Capability is still reported by the caller, not used for the A/B policy.
    return identifiedAsUnrealEngine5 && !KeepNanite(keep) && !KeepNanite(std::getenv("APS5_UE_NO_NANITE_OVERRIDE"));
}

// The command line with Nanite turned off: the original text without its trailing blanks, one space, the arguments.
// A text that ended in a newline still does; an empty or blank text becomes the arguments alone. A text that already
// turns the console variable off is returned unchanged.
inline std::string TurnNaniteOff(std::string_view original) {
    if (original.find("-r.Nanite=0") != std::string_view::npos) return std::string(original);
    const auto end = original.find_last_not_of(" \t\r\n");
    std::string result = end == std::string_view::npos ? std::string(NaniteOff) : std::string(original.substr(0, end + 1)) + ' ' + std::string(NaniteOff);
    if (!original.empty() && original.back() == '\n') result += '\n';
    return result;
}

// Whether the bytes of a Vulkan library image (a dylib or a driver) name the mesh draw entry point; the entry point of an
// extension the library lacks is not in its export table, so its name is nowhere in the image.
inline bool ImageHasMeshTasks(std::FILE* image) {
    if (image == nullptr) return false;
    constexpr std::size_t Chunk = 65536;
    char buffer[Chunk];
    std::string pending;
    while (true) {
        const std::size_t read = std::fread(buffer, 1, Chunk, image);
        if (read == 0) return false;
        pending.append(buffer, read);
        if (pending.find(MeshTasksEntry) != std::string::npos) return true;
        pending.erase(0, pending.size() > MeshTasksEntry.size() - 1 ? pending.size() - (MeshTasksEntry.size() - 1) : 0);
    }
}

}

#endif
