#include "prx/libkernel/UeCommandLine/include/UeCommandLine.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

namespace {

int failures = 0;

void Require(bool condition, const char* what) {
    if (condition) return;
    ++failures;
    std::fprintf(stderr, "FAIL %s\n", what);
}

bool Contains(std::string_view text, std::string_view part) { return text.find(part) != std::string_view::npos; }

std::size_t Count(std::string_view text, std::string_view part) {
    std::size_t found = 0;
    for (std::size_t at = text.find(part); at != std::string_view::npos; at = text.find(part, at + part.size())) ++found;
    return found;
}

void PlainCase() {
    Require(UeCommandLine::Inject(true, true, nullptr), "an Unreal Engine 5 game on a host without mesh shaders gets Nanite turned off");
    Require(!UeCommandLine::Inject(false, true, nullptr), "a game not identified as Unreal Engine 5 keeps its command line");
    Require(UeCommandLine::Inject(true, false, nullptr), "r29 pins the UE5 arguments even with mesh shaders");
    Require(!UeCommandLine::Inject(true, false, "1"), "KEEP wins with mesh shaders");
    setenv("APS5_UE_NO_NANITE_OVERRIDE", "1", 1);
    Require(!UeCommandLine::Inject(true, true, nullptr), "opt out without mesh");
    Require(!UeCommandLine::Inject(true, false, "0"), "opt out with mesh");
    setenv("APS5_UE_NO_NANITE_OVERRIDE", "0", 1);
    Require(UeCommandLine::Inject(true, false, "0"), "zero leaves pinning enabled");
    unsetenv("APS5_UE_NO_NANITE_OVERRIDE");
    Require(!UeCommandLine::Inject(false, false, nullptr), "a game that is neither keeps its command line");
    Require(!UeCommandLine::Inject(true, true, "1"), "APS5_UE_KEEP_NANITE=1 keeps Nanite");
    Require(!UeCommandLine::Inject(true, true, "yes"), "any other value of APS5_UE_KEEP_NANITE keeps Nanite");
    Require(UeCommandLine::Inject(true, true, "0"), "APS5_UE_KEEP_NANITE=0 turns Nanite off");
    Require(UeCommandLine::Inject(true, true, ""), "an empty APS5_UE_KEEP_NANITE turns Nanite off");
}

void NaniteCase() {
    const auto text = UeCommandLine::TurnNaniteOff("-project=\"../../../Everholm/Everholm.uproject\"");
    Require(Contains(text, "-r.Nanite=0"), "the console variable is on the command line");
    Require(Contains(text, "-ini:Engine:[SystemSettings]:r.Nanite=0"), "the SystemSettings section of Engine.ini is overridden");
    Require(Contains(text, "-ini:Engine:[ConsoleVariables]:r.Nanite=0"), "the ConsoleVariables section of Engine.ini is overridden");
    Require(Count(text, "r.Nanite=0") == 3, "each of the three forms appears exactly once");
    Require(Count(text, "-r.Nanite=0") == 1, "the console variable appears exactly once");
    Require(text.back() != ' ' && text.back() != '\n', "the text does not end in a blank");
}

void KeepCase() {
    Require(UeCommandLine::KeepNanite("1"), "APS5_UE_KEEP_NANITE=1 keeps Nanite");
    Require(!UeCommandLine::KeepNanite(nullptr), "without APS5_UE_KEEP_NANITE Nanite is turned off");
    Require(!UeCommandLine::KeepNanite("0"), "APS5_UE_KEEP_NANITE=0 turns Nanite off");
    Require(!UeCommandLine::Inject(true, true, "1"), "Inject keeps Nanite when APS5_UE_KEEP_NANITE=1");
    Require(UeCommandLine::Inject(true, true, "0"), "Inject turns Nanite off when APS5_UE_KEEP_NANITE=0");
    Require(UeCommandLine::TurnNaniteOff(UeCommandLine::NaniteOff) == std::string(UeCommandLine::NaniteOff), "a command line that already turns Nanite off is left alone");
}

void EmptyCase() {
    Require(UeCommandLine::TurnNaniteOff("") == std::string(UeCommandLine::NaniteOff), "an empty command line becomes the arguments");
    Require(UeCommandLine::TurnNaniteOff("  \r\n") == std::string(UeCommandLine::NaniteOff) + "\n", "a blank command line becomes the arguments and keeps its newline");
}

void ArgsCase() {
    const std::string original = "-project=\"../../../Everholm/Everholm.uproject\" -windowed";
    const auto text = UeCommandLine::TurnNaniteOff(original);
    Require(text.starts_with(original), "the original arguments come first, unchanged");
    Require(text == original + ' ' + std::string(UeCommandLine::NaniteOff), "the arguments are appended after one space");
    Require(Count(text, "-project=") == 1, "the original arguments are not repeated");
}

void FlagsCase() {
    Require(UeCommandLine::TurnNaniteOff("-windowed\n") == std::string("-windowed ") + std::string(UeCommandLine::NaniteOff) + "\n", "a final newline is kept");
    Require(UeCommandLine::TurnNaniteOff("-windowed  \n\n") == std::string("-windowed ") + std::string(UeCommandLine::NaniteOff) + "\n", "trailing blanks before the newline are dropped");
    Require(UeCommandLine::TurnNaniteOff("-windowed  ") == std::string("-windowed ") + std::string(UeCommandLine::NaniteOff), "trailing blanks are dropped");
    const auto inside = UeCommandLine::TurnNaniteOff("-a\r\n-b\n");
    Require(inside.starts_with("-a\r\n-b ") && inside.ends_with("\n"), "a newline inside the text is kept and still separates the arguments");
    Require(inside.find("-r.Nanite=0 -r.Nanite=0") == std::string::npos, "the arguments are appended once");
}

void FileCase() {
    Require(UeCommandLine::IsUnrealCommandLineFile("/app0/uecommandline.txt"), "the Unreal command-line file is recognised");
    Require(UeCommandLine::IsUnrealCommandLineFile("/APP0/UECommandLine.txt"), "the Unreal command-line file is recognised in any case");
    Require(!UeCommandLine::IsUnrealCommandLineFile("/app0/uecommandline.txt.bak"), "a longer name is not the Unreal command-line file");
    Require(!UeCommandLine::IsUnrealCommandLineFile("/app0/Engine/uecommandline.txt"), "the file under another directory is not the Unreal command-line file");
    Require(!UeCommandLine::IsUnrealCommandLineFile("/app0/deepfiles"), "another file is not the Unreal command-line file");
    Require(!UeCommandLine::IsUnrealCommandLineFile(""), "an empty path is not the Unreal command-line file");
    Require(!UeCommandLine::IsUnrealCommandLineFile("app0/uecommandline.txt"), "a path without the leading slash is not matched");
}

void ImageCase() {
    Require(!UeCommandLine::ImageHasMeshTasks(nullptr), "no image has no mesh shader");
    std::FILE* plain = std::tmpfile();
    Require(plain != nullptr, "a temporary image is written");
    if (plain == nullptr) return;
    std::fputs("VK_EXT_shader_object vkCmdDrawIndexed vkCmdDrawMeshTasksIndirectCountEXT", plain);
    std::rewind(plain);
    Require(!UeCommandLine::ImageHasMeshTasks(plain), "a Vulkan library without the mesh draw entry point has no mesh shader");
    std::fclose(plain);
    std::FILE* mesh = std::tmpfile();
    Require(mesh != nullptr, "a temporary image is written");
    if (mesh == nullptr) return;
    for (int i = 0; i < 65530; ++i) std::fputc('x', mesh);
    std::fputs("vkCmdDrawMeshTasksEXT", mesh);
    std::rewind(mesh);
    Require(UeCommandLine::ImageHasMeshTasks(mesh), "the mesh draw entry point is found where it straddles two reads");
    std::fclose(mesh);
}

}

int main(int argc, char** argv) {
    unsetenv("APS5_UE_NO_NANITE_OVERRIDE");
    const std::string_view choice = argc > 1 ? argv[1] : "all";
    const auto all = choice == "all";
    if (all || choice == "plain") PlainCase();
    if (all || choice == "nanite") NaniteCase();
    if (all || choice == "keep") KeepCase();
    if (all || choice == "empty") EmptyCase();
    if (all || choice == "args") ArgsCase();
    if (all || choice == "flags") FlagsCase();
    if (all || choice == "file") FileCase();
    if (all || choice == "image") ImageCase();
    if (!all && choice != "plain" && choice != "nanite" && choice != "keep" && choice != "empty" && choice != "args" && choice != "flags" && choice != "file" && choice != "image") {
        std::fprintf(stderr, "usage: %s [all|plain|nanite|keep|empty|args|flags|file|image]\n", argv[0]);
        return 2;
    }
    if (failures != 0) {
        std::fprintf(stderr, "RESULT FAIL ue-command-line case=%*.s failures=%d\n", static_cast<int>(choice.size()), choice.data(), failures);
        return 1;
    }
    std::printf("RESULT PASS ue-command-line case=%*.s\n", static_cast<int>(choice.size()), choice.data());
    return 0;
}
