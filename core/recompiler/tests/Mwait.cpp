#include "ElfImage.hpp"
#include "Translator.hpp"
#include "rx/Runtime.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#include <unistd.h>

namespace {

constexpr std::uint64_t Base = 0x400000;
constexpr std::uint64_t Code = Base + 0x1000;
constexpr std::uint64_t EntryBytes = 0x20;
constexpr std::uint64_t HelperBytes = 0x20;

struct Failure : std::runtime_error {
    using std::runtime_error::runtime_error;
};

void Check(bool condition, const std::string& what) {
    if (!condition) throw Failure(what);
}

void Store(std::vector<std::uint8_t>& out, std::size_t offset, std::uint64_t value, unsigned bytes) {
    for (unsigned index = 0; index < bytes; ++index) out[offset + index] = static_cast<std::uint8_t>(value >> (8 * index));
}

std::vector<std::uint8_t> MakeImage(const std::vector<std::uint8_t>& code) {
    std::vector<std::uint8_t> file(0x1000, 0);
    const std::uint8_t ident[16] = {0x7F, 'E', 'L', 'F', 2, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    std::copy(ident, ident + 16, file.begin());
    Store(file, 16, 2, 2);
    Store(file, 18, 62, 2);
    Store(file, 20, 1, 4);
    Store(file, 24, Code, 8);
    Store(file, 32, 64, 8);
    Store(file, 52, 64, 2);
    Store(file, 54, 56, 2);
    Store(file, 56, 4, 2);
    Store(file, 58, 64, 2);
    Store(file, 60, 7, 2);
    Store(file, 62, 6, 2);
    Store(file, 64, 1, 4);
    Store(file, 68, 5, 4);
    Store(file, 80, Base, 8);
    Store(file, 88, Base, 8);
    Store(file, 96, 0x1000 + code.size(), 8);
    Store(file, 104, 0x1000 + code.size(), 8);
    Store(file, 112, 0x1000, 8);
    file.insert(file.end(), code.begin(), code.end());
    const std::uint64_t symbolTable = file.size();
    file.resize(file.size() + 3 * 24, 0);
    const std::uint64_t symbols[2][2] = {{Code, EntryBytes}, {Code + 0x20, HelperBytes}};
    const std::uint64_t symbolNames[2] = {1, 10};
    for (std::size_t index = 0; index < 2; ++index) {
        Store(file, symbolTable + 24 * (index + 1), symbolNames[index], 4);
        Store(file, symbolTable + 24 * (index + 1) + 4, 0x12, 4);
        Store(file, symbolTable + 24 * (index + 1) + 6, 1, 2);
        Store(file, symbolTable + 24 * (index + 1) + 8, symbols[index][0], 8);
        Store(file, symbolTable + 24 * (index + 1) + 16, symbols[index][1], 8);
    }
    const std::uint64_t strings = file.size();
    const std::string names = std::string("\0rx_entry\0rx_helper\0", sizeof("\0rx_entry\0rx_helper\0") - 1);
    file.insert(file.end(), names.begin(), names.end());
    const std::uint64_t sectionNames = file.size();
    const std::string sections = std::string("\0.text\0.data\0.reladata\0.symtab\0.strtab\0.shstrtab\0", sizeof("\0.text\0.data\0.reladata\0.symtab\0.strtab\0.shstrtab\0") - 1);
    file.insert(file.end(), sections.begin(), sections.end());
    file.resize((file.size() + 7) & ~std::uint64_t{7}, 0);
    const std::uint64_t headers = file.size();
    file.resize(file.size() + 7 * 64, 0);
    Store(file, headers + 64 + 4, 1, 4);
    Store(file, headers + 64 + 8, 6, 8);
    Store(file, headers + 64 + 16, Code, 8);
    Store(file, headers + 64 + 24, 0x1000, 8);
    Store(file, headers + 64 + 32, code.size(), 8);
    Store(file, headers + 64 + 48, 16, 8);
    Store(file, headers + 2 * 64 + 4, 1, 4);
    Store(file, headers + 2 * 64 + 8, 3, 8);
    Store(file, headers + 3 * 64 + 4, 1, 4);
    Store(file, headers + 3 * 64 + 8, 0x19, 8);
    Store(file, headers + 3 * 64 + 24, 0x3100, 8);
    Store(file, headers + 4 * 64 + 4, 2, 4);
    Store(file, headers + 4 * 64 + 24, symbolTable, 8);
    Store(file, headers + 4 * 64 + 32, 3 * 24, 8);
    Store(file, headers + 4 * 64 + 40, 5, 4);
    Store(file, headers + 4 * 64 + 44, 1, 4);
    Store(file, headers + 4 * 64 + 56, 24, 8);
    Store(file, headers + 5 * 64 + 4, 3, 4);
    Store(file, headers + 5 * 64 + 24, strings, 8);
    Store(file, headers + 5 * 64 + 32, names.size(), 8);
    Store(file, headers + 6 * 64 + 4, 3, 4);
    Store(file, headers + 6 * 64 + 24, sectionNames, 8);
    Store(file, headers + 6 * 64 + 32, sections.size(), 8);
    Store(file, 40, headers, 8);
    file.resize(0x3150, 0);
    const std::uint64_t dynamic[2][2] = {{0, 0}, {0, 0}};
    for (std::size_t index = 0; index < 2; ++index) {
        Store(file, 0x3000 + 16 * index, dynamic[index][0], 8);
        Store(file, 0x3000 + 16 * index + 8, dynamic[index][1], 8);
    }
    Store(file, 56, 4, 2);
    Store(file, 64 + 56, 1, 4);
    Store(file, 64 + 56 + 4, 6, 8);
    Store(file, 64 + 56 + 8, 0x3000, 8);
    Store(file, 64 + 56 + 16, Base + 0x3000, 8);
    Store(file, 64 + 56 + 24, Base + 0x3000, 8);
    Store(file, 64 + 56 + 32, 0x150, 8);
    Store(file, 64 + 56 + 40, 0x150, 8);
    Store(file, 64 + 56 + 48, 0x1000, 8);
    Store(file, 64 + 2 * 56, 2, 4);
    Store(file, 64 + 2 * 56 + 8, 0x3100, 8);
    Store(file, 64 + 2 * 56 + 16, Base + 0x3100, 8);
    Store(file, 64 + 2 * 56 + 24, Base + 0x3100, 8);
    return file;
}

class TemporaryFile {
public:
    explicit TemporaryFile(const std::vector<std::uint8_t>& bytes) {
        path = std::filesystem::temp_directory_path() / ("rx_mwait_" + std::to_string(::getpid()) + ".elf");
        std::ofstream stream(path, std::ios::binary | std::ios::trunc);
        stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        Check(static_cast<bool>(stream), "cannot write the test image");
    }
    ~TemporaryFile() {
        std::error_code error;
        std::filesystem::remove(path, error);
    }
    std::filesystem::path path;
};

rx::ElfImage Load(const std::vector<std::uint8_t>& bytes) {
    TemporaryFile file(bytes);
    return rx::ElfImage::Load(file.path);
}

std::size_t Count(const std::string& text, const std::string& needle) {
    std::size_t count = 0;
    for (std::size_t at = text.find(needle); at != std::string::npos; at = text.find(needle, at + needle.size())) ++count;
    return count;
}

std::string UnsupportedList(const rx::TranslationReport& report) {
    std::string text;
    for (const auto& [mnemonic, count] : report.unsupported) text += " " + mnemonic + "=" + std::to_string(count);
    return text;
}

std::uint64_t MicrosSince(std::chrono::steady_clock::time_point start) {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count());
}

void ExpectBounded(std::uint64_t elapsed, std::uint32_t micros, const char* what) {
    Check(elapsed + 16 >= micros, std::string(what) + " returned before its slice elapsed: " + std::to_string(elapsed));
    Check(elapsed < static_cast<std::uint64_t>(micros) + 50000, std::string(what) + " ran far past its slice: " + std::to_string(elapsed));
}

const std::uint8_t Entry[] = {
    0x48, 0x8b, 0x07,
    0x31, 0xc9,
    0x31, 0xd2,
    0x0f, 0x0d, 0x0f,
    0x0f, 0x0d, 0x07,
    0x0f, 0x01, 0xfa,
    0xb9, 0x02, 0x00, 0x00, 0x00,
    0xbb, 0xe8, 0x03, 0x00, 0x00,
    0x0f, 0x01, 0xfb,
    0x31, 0xc0,
    0xc3,
};
const std::uint8_t Helper[] = {
    0x48, 0x8b, 0x07,
    0x31, 0xc9,
    0x0f, 0x01, 0xc8,
    0x0f, 0x01, 0xc9,
    0x31, 0xc0,
    0xc3,
};

void Translation() {
    std::vector<std::uint8_t> code(Entry, Entry + sizeof(Entry));
    code.resize(0x20, 0xcc);
    code.insert(code.end(), Helper, Helper + sizeof(Helper));
    code.resize(0x40, 0xcc);
    const auto image = Load(MakeImage(code));
    const auto functions = rx::DiscoverFunctions(image, image.Functions());
    Check(functions.size() == 2, "the monitor / mwait functions were not both discovered: " + std::to_string(functions.size()));
    const auto translation = rx::Translate(image, functions);
    const std::string& source = translation.source;
    if (const char* dump = std::getenv("RX_MWAIT_DUMP")) {
        std::ofstream stream(dump, std::ios::binary | std::ios::trunc);
        stream << source;
    }
    Check(translation.report.unsupportedInstructions == 0, "monitor / mwait / prefetch family still emit stop stubs:" + UnsupportedList(translation.report));
    Check(Count(source, "rx::Unimplemented(") == 0, "a stop stub remains in the translated functions");
    Check(Count(source, "rx::GuestMwait(ctx, static_cast<std::uint32_t>(r1), static_cast<std::uint32_t>(r3));") == 1, "mwaitx must read ECX and EBX and call rx::GuestMwait once");
    Check(Count(source, "rx::GuestMwait(ctx, static_cast<std::uint32_t>(r1), 0);") == 1, "mwait must read ECX and call rx::GuestMwait once without a timer");
    Check(Count(source, "std::uint64_t r1 = ctx->gpr[1];") == 2, "both prologues must load ECX");
    Check(Count(source, "std::uint64_t r3 = ctx->gpr[3];") == 1, "the mwaitx prologue must load EBX");
    std::printf("  translated: monitorx / mwaitx / monitor / mwait / prefetchw / prefetch without a stop stub, %zu instructions\n", translation.report.instructions);
}

void BoundedWait() {
    const std::uint32_t least = rx::MwaitWaitMicros(0, 0);
    const std::uint32_t most = rx::MwaitWaitMicros(0x2, 0xFFFFFFFFu);
    Check(least >= 16 && least <= 1000, "an untimed mwait must still yield a bounded slice: " + std::to_string(least));
    Check(most > least && most <= 5000, "a huge mwaitx timer must be capped: " + std::to_string(most));
    Check(rx::MwaitWaitMicros(0x2, 0) == least, "mwaitx with a zero timer is an untimed wait");
    Check(rx::MwaitWaitMicros(0x2, 1000) == least, "the PS5 timer of 1000 guest-TSC clocks is shorter than the minimum slice");
    Check(rx::MwaitWaitMicros(0x1, 0xFFFFFFFFu) == least, "the timer only counts when ECX bit 1 is set");
    Check(rx::MwaitWaitMicros(0x2, 0xFFFFFFFFu) == most, "the timer is monotone in EBX at the cap");

    auto start = std::chrono::steady_clock::now();
    rx::GuestMwait(nullptr, 0x2, 1000);
    const std::uint64_t shortWait = MicrosSince(start);
    ExpectBounded(shortWait, least, "mwaitx with the PS5 timer");

    start = std::chrono::steady_clock::now();
    rx::GuestMwait(nullptr, 0x2, 0xFFFFFFFFu);
    const std::uint64_t capped = MicrosSince(start);
    ExpectBounded(capped, most, "mwaitx with a huge timer");
    Check(capped < 200000, "a huge timer was not capped: " + std::to_string(capped));

    start = std::chrono::steady_clock::now();
    rx::GuestMwait(nullptr, 0, 0);
    const std::uint64_t untimed = MicrosSince(start);
    ExpectBounded(untimed, least, "untimed mwait");
    std::printf("  bounded wait: slice %u us (timer 1000: %llu us, timer 0xffffffff: %llu us, untimed: %llu us)\n", least,
        static_cast<unsigned long long>(shortWait), static_cast<unsigned long long>(capped), static_cast<unsigned long long>(untimed));
}

}

int main() {
    try {
        std::printf("rx_mwait_test:\n");
        Translation();
        BoundedWait();
    } catch (const std::exception& error) {
        std::printf("rx_mwait_test: %s\n", error.what());
        return 1;
    }
    std::printf("rx_mwait_test: ok\n");
    return 0;
}
