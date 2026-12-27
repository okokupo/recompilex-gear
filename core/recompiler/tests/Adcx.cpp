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
        path = std::filesystem::temp_directory_path() / ("rx_adcx_" + std::to_string(::getpid()) + ".elf");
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

const std::uint8_t Entry[] = {
    0x66, 0x44, 0x0f, 0x38, 0xf6, 0xf1,
    0x66, 0x0f, 0x38, 0xf6, 0xc2,
    0x66, 0x4c, 0x0f, 0x38, 0xf6, 0xe2,
    0xc3,
};
const std::uint8_t Helper[] = {
    0xf0, 0x48, 0x0f, 0xab, 0x0f,
    0xf0, 0x0f, 0xab, 0x77, 0x08,
    0xf3, 0x0f, 0x38, 0xf6, 0xc2,
    0xf3, 0x4c, 0x0f, 0x38, 0xf6, 0xe2,
    0xc3,
};

void CarryChains() {
    std::vector<std::uint8_t> code(Entry, Entry + sizeof(Entry));
    code.resize(0x20, 0xcc);
    code.insert(code.end(), Helper, Helper + sizeof(Helper));
    code.resize(0x40, 0xcc);
    const auto image = Load(MakeImage(code));
    const auto functions = rx::DiscoverFunctions(image, image.Functions());
    Check(functions.size() == 2, "the two carry-chain functions were not both discovered: " + std::to_string(functions.size()));
    const auto translation = rx::Translate(image, functions);
    const std::string& source = translation.source;
    if (const char* dump = std::getenv("RX_ADCX_DUMP")) {
        std::ofstream stream(dump, std::ios::binary | std::ios::trunc);
        stream << source;
    }
    Check(translation.report.unsupportedInstructions == 0, "a carry-chain add or a locked bit test still emits a stop stub: " + UnsupportedList(translation.report));
    Check(Count(source, "rx::Unimplemented(") == 0, "a stop stub remains in the translated functions");
    // The unsigned carry out, not signed overflow, feeds both ADX chains.
    Check(Count(source, "const std::uint32_t total = static_cast<std::uint32_t>(sum + (flags.cf ? 1 : 0)); flags.cf = sum < left || total < sum;") == 2,
        "adcx r32 writes CF from the carry out of bit 31");
    Check(Count(source, "const std::uint64_t total = static_cast<std::uint64_t>(sum + (flags.cf ? 1 : 0)); flags.cf = sum < left || total < sum;") == 1,
        "adcx r64 writes CF from the carry out of bit 63");
    Check(Count(source, "const std::uint32_t total = static_cast<std::uint32_t>(sum + (flags.of ? 1 : 0)); flags.of = sum < left || total < sum;") == 1,
        "adox r32 writes OF from the carry out of bit 31");
    Check(Count(source, "const std::uint64_t total = static_cast<std::uint64_t>(sum + (flags.of ? 1 : 0)); flags.of = sum < left || total < sum;") == 1,
        "adox r64 writes OF from the carry out of bit 63");
    Check(Count(source, "+ (flags.cf ? 1 : 0)") == 3 && Count(source, "+ (flags.of ? 1 : 0)") == 2, "adcx adds CF, adox adds OF");
    Check(Count(source, "flags.cf = ") == 2 + 3 + 2 && Count(source, "flags.of = ") == 2 + 2 && Count(source, "flags.zf = ") == 2 && Count(source, "flags.sf = ") == 2 &&
          Count(source, "flags.pf = ") == 2 && Count(source, "flags.af = ") == 2,
        "adcx and adox leave every other flag alone");
    Check(Count(source, "const std::int64_t bit = static_cast<std::int64_t>(static_cast<std::uint64_t>(r1)); "
                        "const std::uint64_t at = ea + static_cast<std::uint64_t>((bit >> 6) * 8); "
                        "const std::uint64_t mask = static_cast<std::uint64_t>(std::uint64_t{1} << (bit & 63));") == 1 &&
          Count(source, "const std::uint64_t old = rx::AtomicFetch<std::uint64_t, rx::AtomicOp::Or>(at, mask); flags.cf = (old & mask) != 0;") == 1,
        "lock bts addresses the word with signed bit offset rcx, setting CF from the old bit");
    Check(Count(source, "const std::int64_t bit = static_cast<std::int32_t>(static_cast<std::uint32_t>(static_cast<std::uint32_t>(r6))); "
                        "const std::uint64_t at = ea + static_cast<std::uint64_t>((bit >> 5) * 4); "
                        "const std::uint32_t mask = static_cast<std::uint32_t>(std::uint32_t{1} << (bit & 31));") == 1 &&
          Count(source, "const std::uint32_t old = rx::AtomicFetch<std::uint32_t, rx::AtomicOp::Or>(at, mask); flags.cf = (old & mask) != 0;") == 1,
        "lock bts addresses the word with signed bit offset esi, setting CF from the old bit");
    std::printf("  carry chains: adcx x3, adox x2 translated, other flags untouched; lock bts with register offsets x2\n");
}

}

int main() {
    try {
        std::printf("rx_adcx_test:\n");
        CarryChains();
    } catch (const std::exception& error) {
        std::printf("rx_adcx_test: %s\n", error.what());
        return 1;
    }
    std::printf("rx_adcx_test: ok\n");
    return 0;
}
