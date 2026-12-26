#include "prx/libSceAgcDriver/Graphics/include/HangDump.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <string_view>

namespace {

int failures = 0;

void Require(bool condition, const std::string& what) {
    if (condition) return;
    ++failures;
    std::fprintf(stderr, "FAIL %s\n", what.c_str());
}

std::filesystem::path scratch;

std::filesystem::path ScratchDirectory() {
    const auto base = std::filesystem::temp_directory_path() / ("agc-hang-dump-" + std::to_string(std::hash<std::thread::id>{}(std::this_thread::get_id())));
    std::error_code error;
    std::filesystem::remove_all(base, error);
    std::filesystem::create_directories(base, error);
    return base;
}

std::string ReadAll(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

std::string Logged() {
    std::FILE* file = std::tmpfile();
    Require(file != nullptr, "the test could open a temporary file");
    if (file == nullptr) return {};
    ::AgcDriver::HangDump::WriteRecent(file);
    std::fflush(file);
    std::rewind(file);
    std::string text;
    char buffer[4096];
    while (const std::size_t size = std::fread(buffer, 1, sizeof(buffer), file)) text.append(buffer, size);
    std::fclose(file);
    return text;
}

bool HasLine(const std::string& text, std::string_view part) { return text.find(part) != std::string::npos; }

std::vector<::AgcDriver::HangDump::Program> TwoPrograms(std::span<const std::uint64_t> addresses, std::size_t maxPrograms) noexcept {
    std::vector<::AgcDriver::HangDump::Program> programs;
    for (const auto address : addresses) {
        if (programs.size() >= maxPrograms) break;
        ::AgcDriver::HangDump::Program program;
        program.program = address;
        program.pipeline = 0x61b918500;
        program.moduleLow = 0x21d872bc150fd1ce;
        program.moduleHigh = 0x64c16735fc7239fe;
        if (address == 0x15b322300) {
            program.spirv = {0x636261u, 0u};  // "abc\0" in little endian
            program.guest = {0x74616362u, 0u};
        } else {
            program.spirv = {0x636261u, 0u};
        }
        programs.push_back(std::move(program));
    }
    return programs;
}

void ShaCase() {
    Require(::AgcDriver::HangDump::Sha256Hex(std::span<const std::uint8_t>{}) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "sha256 of the empty input");
    const std::uint8_t abc[] = {'a', 'b', 'c'};
    Require(::AgcDriver::HangDump::Sha256Hex(std::span<const std::uint8_t>(abc, 3)) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "sha256 of abc");
    const std::string million(1'000'000, 'a');
    Require(::AgcDriver::HangDump::Sha256Hex(std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(million.data()), million.size())) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0", "sha256 of a million a's (many blocks)");
    const std::uint32_t words[] = {0x636261u};
    Require(::AgcDriver::HangDump::Sha256Hex(std::span<const std::uint32_t>(words, 1)) == "dc1114cd074914bd872cc1f9a23ec910ea2203bc79779ab2e17da25782a624fc", "sha256 of one word as four bytes");
}

void RootCase() {
    Require(::getenv("APS5_HANG_DUMP_DIR") == nullptr, "the root case starts without APS5_HANG_DUMP_DIR");
    Require(::AgcDriver::HangDump::RootDirectory({}).empty(), "no cache directory names no root");
    Require(::AgcDriver::HangDump::RootDirectory("/data/Documents/RecompileX/ShaderCache/PPSA23372") == std::filesystem::path("/data/Documents/RecompileX/PPSA23372"), "the game directory beside the ShaderCache directory");
    Require(::AgcDriver::HangDump::RootDirectory("/ShaderCache").empty(), "a cache directory without a game component names no root");
}

void OverrideCase() {
    Require(::AgcDriver::HangDump::RootDirectory("/data/Documents/RecompileX/ShaderCache/PPSA23372") == std::filesystem::path("/tmp/hang-here"), "APS5_HANG_DUMP_DIR replaces the derived directory");
}

void WriteCase() {
    ::AgcDriver::SubmitRing::ResetForTest();
    ::AgcDriver::SubmitRing::SetWaiting(0, false);
    const ::AgcDriver::SubmitRing::Dispatch dispatches[2] = {{8, 8, 2, 0x15b322300, 0x61b918500, false}, {1, 1, 1, 0x5beb68a00, 0x61b918500, false}};
    const auto batch = ::AgcDriver::SubmitRing::Record(::AgcDriver::SubmitRing::Tag::Recorder, ::AgcDriver::SubmitRing::ComposeId(1, 1), "batch=1:1 disp=2");
    ::AgcDriver::SubmitRing::NoteDispatches(batch, dispatches);
    scratch = ScratchDirectory();
    ::AgcDriver::HangDump::SetCacheDirectoryProvider([]() -> std::filesystem::path { return scratch / "RecompileX" / "ShaderCache" / "PPSA23372"; });
    ::AgcDriver::HangDump::SetProvider(&TwoPrograms);
    const std::string log = Logged();
    Require(HasLine(log, "[gpu] hang-dump ") && HasLine(log, " bytes=8 sha256=ce3172860f253e5bfdc1556198b48076f408dd224a83bbb75bd97a5f80374efd prog=0x15b322300 pipe=0x61b918500 module=64c16735fc7239fe21d872bc150fd1ce source=spirv"), "the SPIR-V file is logged with its bytes, digest, program, pipeline and module: " + log);
    Require(HasLine(log, " prog=0x5beb68a00 pipe=0x61b918500 module=64c16735fc7239fe21d872bc150fd1ce source=spirv"), "the second program is logged too");
    Require(HasLine(log, " prog=0x15b322300 pipe=0x61b918500 module=64c16735fc7239fe21d872bc150fd1ce source=guest"), "the guest binary of the first program is logged");
    Require(HasLine(log, "[gpu] hang-dump 3 file(s), 24 bytes in "), "three files and twenty-four bytes: " + log);
    const auto dump = scratch / "RecompileX" / "PPSA23372" / "gpu-hang";
    Require(std::filesystem::exists(dump), "the dump is under the game data directory: " + dump.string());
    std::error_code error;
    int directories = 0;
    for (const auto& entry : std::filesystem::directory_iterator(dump, error)) {
        (void)entry;
        ++directories;
    }
    Require(directories == 1, "one timestamped directory per dump");
    std::filesystem::path spv, guest, manifest, second;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(dump, error)) {
        if (entry.path().filename() == "15b322300.spv") spv = entry.path();
        if (entry.path().filename() == "15b322300.guest.bin") guest = entry.path();
        if (entry.path().filename() == "manifest.txt") manifest = entry.path();
        if (entry.path().filename() == "5beb68a00.spv") second = entry.path();
    }
    Require(!spv.empty() && ReadAll(spv) == std::string("abc\0\0\0\0\0", 8), "the .spv file holds the SPIR-V bytes");
    Require(!guest.empty() && ReadAll(guest) == std::string("bcat\0\0\0\0", 8), "the .guest.bin file holds the guest words");
    Require(!second.empty(), "the second program's SPIR-V is written");
    const auto manifestText = ReadAll(manifest);
    Require(HasLine(manifestText, "5beb68a00.spv 8 ") && !HasLine(manifestText, "5beb68a00.guest.bin"), "no guest file for a program without guest words: " + manifestText);
    Require(HasLine(manifestText, "15b322300.spv 8 ce3172860f253e5bfdc1556198b48076f408dd224a83bbb75bd97a5f80374efd") && HasLine(manifestText, "15b322300.guest.bin 8 "), "the manifest names each file with its bytes and digest: " + manifestText);
    ::AgcDriver::HangDump::SetProvider(nullptr);
    ::AgcDriver::HangDump::SetCacheDirectoryProvider(nullptr);
}

void NoneCase() {
    ::AgcDriver::SubmitRing::ResetForTest();
    ::AgcDriver::HangDump::SetCacheDirectoryProvider(nullptr);
    ::AgcDriver::HangDump::SetProvider(nullptr);
    std::string log = Logged();
    Require(HasLine(log, "[gpu] hang-dump skipped: the driver holds no program source"), "without a driver source nothing is written: " + log);
    ::AgcDriver::HangDump::SetProvider(&TwoPrograms);
    log = Logged();
    Require(HasLine(log, "[gpu] hang-dump skipped: the submit ring names no compute dispatch"), "a ring without dispatches names no program: " + log);
    const ::AgcDriver::SubmitRing::Dispatch dispatches[1] = {{1, 1, 1, 0x15b322300, 0x61b918500, false}};
    const auto batch = ::AgcDriver::SubmitRing::Record(::AgcDriver::SubmitRing::Tag::Recorder, ::AgcDriver::SubmitRing::ComposeId(1, 1), "batch=1:1 disp=1");
    ::AgcDriver::SubmitRing::NoteDispatches(batch, dispatches);
    log = Logged();
    Require(HasLine(log, "[gpu] hang-dump skipped: no game data directory (set APS5_HANG_DUMP_DIR)"), "a dispatch without a known directory is reported, not written: " + log);
    ::AgcDriver::HangDump::SetCacheDirectoryProvider([]() -> std::filesystem::path { return std::filesystem::path("/proc/nonexistent-game-dir/ShaderCache/Game"); });
    log = Logged();
    Require(HasLine(log, "[gpu] hang-dump skipped: cannot create "), "a directory that cannot be created is reported: " + log);
    ::AgcDriver::HangDump::SetCacheDirectoryProvider(nullptr);
    ::AgcDriver::HangDump::SetProvider(nullptr);
}

void OffCase() {
    ::AgcDriver::SubmitRing::ResetForTest();
    scratch = ScratchDirectory();
    ::AgcDriver::HangDump::SetCacheDirectoryProvider([]() -> std::filesystem::path { return scratch / "RecompileX" / "ShaderCache" / "PPSA23372"; });
    ::AgcDriver::HangDump::SetProvider(&TwoPrograms);
    const ::AgcDriver::SubmitRing::Dispatch dispatches[1] = {{1, 1, 1, 0x15b322300, 0x61b918500, false}};
    ::AgcDriver::SubmitRing::NoteDispatches(::AgcDriver::SubmitRing::Record(::AgcDriver::SubmitRing::Tag::Recorder, ::AgcDriver::SubmitRing::ComposeId(1, 1), "batch=1:1 disp=1"), dispatches);
    const std::string log = Logged();
    Require(log.empty(), "a switched-off dump writes no line: " + log);
    Require(!std::filesystem::exists(scratch / "RecompileX"), "a switched-off dump writes no file");
    ::AgcDriver::HangDump::SetProvider(nullptr);
    ::AgcDriver::HangDump::SetCacheDirectoryProvider(nullptr);
}

}

int main(int argc, char** argv) {
    const std::string_view choice = argc > 1 ? argv[1] : "sha";
    if (choice == "sha") {
        ShaCase();
    } else if (choice == "root") {
        RootCase();
    } else if (choice == "override") {
        OverrideCase();
    } else if (choice == "write") {
        WriteCase();
    } else if (choice == "none") {
        NoneCase();
    } else if (choice == "off") {
#if defined(_WIN32)
        _putenv_s("APS5_NO_HANG_DUMP", "1");
#else
        ::setenv("APS5_NO_HANG_DUMP", "1", 1);
#endif
        OffCase();
    } else {
        std::fprintf(stderr, "usage: %s [sha|root|override|write|none|off]\n", argv[0]);
        return 2;
    }
    std::error_code error;
    std::filesystem::remove_all(std::filesystem::temp_directory_path() / ("agc-hang-dump-" + std::to_string(std::hash<std::thread::id>{}(std::this_thread::get_id()))), error);
    if (failures != 0) {
        std::fprintf(stderr, "RESULT FAIL hang-dump case=%*.s failures=%d\n", static_cast<int>(choice.size()), choice.data(), failures);
        return 1;
    }
    std::printf("RESULT PASS hang-dump case=%*.s\n", static_cast<int>(choice.size()), choice.data());
    return 0;
}
