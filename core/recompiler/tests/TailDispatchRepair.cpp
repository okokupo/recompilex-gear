
#include "ElfImage.hpp"
#include "Translator.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <format>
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

void Append(std::vector<std::uint8_t>& out, std::uint64_t value, unsigned bytes) {
    for (unsigned index = 0; index < bytes; ++index) out.push_back(static_cast<std::uint8_t>(value >> (8 * index)));
}

void Store(std::vector<std::uint8_t>& out, std::size_t offset, std::uint64_t value, unsigned bytes) {
    for (unsigned index = 0; index < bytes; ++index) out[offset + index] = static_cast<std::uint8_t>(value >> (8 * index));
}

std::vector<std::uint8_t> MakeImage(const std::vector<std::uint8_t>& code, const std::vector<std::uint64_t>& addends) {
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
    Store(file, headers + 3 * 64 + 32, addends.size() * 24, 8);
    Store(file, headers + 3 * 64 + 40, 48, 8);
    Store(file, headers + 3 * 64 + 56, 24, 8);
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

    file.resize(0x2000 + addends.size() * 8, 0);
    file.resize(0x3150, 0);
    const std::uint64_t dynamic[4][2] = {{7, Base + 0x3100}, {8, addends.size() * 24}, {9, 24}, {0, 0}};
    for (std::size_t index = 0; index < 4; ++index) {
        Store(file, 0x3000 + 16 * index, dynamic[index][0], 8);
        Store(file, 0x3000 + 16 * index + 8, dynamic[index][1], 8);
    }
    for (std::size_t index = 0; index < addends.size(); ++index) {
        Store(file, 0x3100 + 24 * index, Base + 0x2000 + 8 * index, 8);
        Store(file, 0x3100 + 24 * index + 8, 8, 8);
        Store(file, 0x3100 + 24 * index + 16, addends[index], 8);
    }
    Store(file, 56, 4, 2);
    Store(file, 64 + 56, 1, 4);
    Store(file, 64 + 56 + 4, 6, 8);
    Store(file, 64 + 56 + 8, 0x2000, 8);
    Store(file, 64 + 56 + 16, Base + 0x2000, 8);
    Store(file, 64 + 56 + 24, Base + 0x2000, 8);
    Store(file, 64 + 56 + 32, addends.size() * 8, 8);
    Store(file, 64 + 56 + 40, addends.size() * 8, 8);
    Store(file, 64 + 56 + 48, 0x1000, 8);
    Store(file, 64 + 2 * 56, 2, 4);
    Store(file, 64 + 2 * 56 + 8, 0x3000, 8);
    Store(file, 64 + 2 * 56 + 16, Base + 0x3000, 8);
    Store(file, 64 + 2 * 56 + 24, Base + 0x3000, 8);
    Store(file, 64 + 2 * 56 + 32, 4 * 16, 8);
    Store(file, 64 + 3 * 56, 1, 4);
    Store(file, 64 + 3 * 56 + 4, 6, 8);
    Store(file, 64 + 3 * 56 + 8, 0x3000, 8);
    Store(file, 64 + 3 * 56 + 16, Base + 0x3000, 8);
    Store(file, 64 + 3 * 56 + 24, Base + 0x3000, 8);
    Store(file, 64 + 3 * 56 + 32, 0x150, 8);
    Store(file, 64 + 3 * 56 + 40, 0x150, 8);
    Store(file, 64 + 3 * 56 + 48, 0x1000, 8);
    return file;
}

class TemporaryFile {
public:
    explicit TemporaryFile(const std::vector<std::uint8_t>& bytes) {
        path = std::filesystem::temp_directory_path() / ("rx_tail_dispatch_repair_" + std::to_string(::getpid()) + "_" + std::to_string(serial++) + ".elf");
        std::ofstream stream(path, std::ios::binary | std::ios::trunc);
        stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        Check(static_cast<bool>(stream), "cannot write the test image");
    }
    ~TemporaryFile() {
        std::error_code error;
        std::filesystem::remove(path, error);
    }
    static inline std::uint64_t serial = 0;
    std::filesystem::path path;
};

rx::ElfImage Load(const std::vector<std::uint8_t>& bytes) {
    TemporaryFile file(bytes);
    return rx::ElfImage::Load(file.path);
}

const rx::ImageSymbol* FunctionAt(const std::vector<rx::ImageSymbol>& functions, std::uint64_t address) {
    const auto found = std::find_if(functions.begin(), functions.end(), [address](const rx::ImageSymbol& symbol) { return symbol.address == address; });
    return found == functions.end() ? nullptr : &*found;
}

std::string Hex(std::uint64_t value) {
    return std::format("{:#x}", value);
}

std::string FunctionName(std::uint64_t address) {
    return std::format("F_{:x}", address);
}

std::vector<std::uint8_t> Prologue() {
    std::vector<std::uint8_t> code;
    code.push_back(0xE8);
    Append(code, Code + 0x20 - (Code + 5), 4);
    code.push_back(0xC3);
    code.resize(0x20, 0xCC);
    code.insert(code.end(), {0xB8, 0x2A, 0x00, 0x00, 0x00, 0xC3});
    code.resize(0x40, 0xCC);
    return code;
}

std::vector<std::uint8_t> CutImage() {
    auto code = Prologue();
    code.insert(code.end(), {0x48, 0x8B, 0x05, 0x31, 0xC0, 0x90, 0x90});
    code.insert(code.end(), {0x48, 0x83, 0xC0, 0x05, 0xC3});
    code.resize(0x60, 0xCC);
    return code;
}

std::vector<std::uint8_t> HoleImage() {
    auto code = Prologue();
    code.insert(code.end(), {0xB8, 0x01, 0x00, 0x00, 0x00});
    code.insert(code.end(), {0x48, 0xB8, 0xB8, 0x2A, 0x00, 0x00, 0x00, 0xC3, 0x00, 0x00});
    code.push_back(0xC3);
    code.resize(0x60, 0xCC);
    return code;
}

std::vector<std::uint8_t> PaddingImage() {
    auto code = Prologue();
    code.insert(code.end(), {0xB8, 0x01, 0x00, 0x00, 0x00});
    code.push_back(0xE8);
    Append(code, Code + 0x20 - (Code + 0x4A), 4);
    code.insert(code.end(), {0x0F, 0x1F, 0x40, 0x00});
    code.insert(code.end(), {0xB8, 0x03, 0x00, 0x00, 0x00, 0xC3});
    code.resize(0x60, 0xCC);
    return code;
}

void CheckTable(const std::vector<rx::ImageSymbol>& functions, const std::vector<std::pair<std::uint64_t, std::uint64_t>>& expected, const char* what) {
    Check(functions.size() == expected.size(), std::string(what) + ": unexpected function count " + std::to_string(functions.size()));
    for (std::size_t index = 0; index < functions.size(); ++index) {
        Check(functions[index].size != 0, std::string(what) + ": empty function " + functions[index].name);
        if (index != 0) Check(functions[index - 1].address + functions[index - 1].size <= functions[index].address, std::string(what) + ": functions overlap or are unsorted");
        Check(functions[index].address == expected[index].first && functions[index].size == expected[index].second,
              std::string(what) + ": function " + std::to_string(index) + " is " + Hex(functions[index].address) + "+" + std::to_string(functions[index].size) + ", expected " +
                  Hex(expected[index].first) + "+" + std::to_string(expected[index].second));
    }
}

std::size_t FallThroughDispatches(const std::string& source) {
    constexpr std::string_view transfer = "rx::Dispatch(ctx, rx_module_base + ";
    constexpr std::string_view target = ", rx_module_base + ";
    std::size_t count = 0;
    for (std::size_t at = source.find(transfer); at != std::string::npos; at = source.find(transfer, at + 1)) {
        const auto first = source.find(target, at);
        if (first != at + transfer.size()) continue;
        const auto second = source.find(");", first);
        if (second == std::string::npos) continue;
        if (source.substr(at + transfer.size(), first - at - transfer.size()) == source.substr(first + target.size(), second - first - target.size())) ++count;
    }
    return count;
}

void Seeds(bool enabled) {
    if (enabled) {
        setenv("RX_SEED_POINTERS", "1", 1);
        setenv("RX_SEED_PROLOGUES", "1", 1);
        setenv("RX_SEED_ENTRIES", "1", 1);
    } else {
        unsetenv("RX_SEED_POINTERS");
        unsetenv("RX_SEED_PROLOGUES");
        unsetenv("RX_SEED_ENTRIES");
    }
}

void CheckRepaired(const std::vector<std::uint8_t>& bytes, const std::vector<std::uint64_t>& addends, const std::vector<std::pair<std::uint64_t, std::uint64_t>>& expected,
                   const std::vector<std::uint64_t>& tails, const char* what) {
    const auto image = Load(MakeImage(bytes, addends));
    Seeds(true);
    unsetenv("RX_NO_TAIL_REPAIR");
    const auto functions = rx::DiscoverFunctions(image, image.Functions());
    CheckTable(functions, expected, what);
    const auto translation = rx::Translate(image, functions, {});
    Check(translation.report.functions == functions.size() && translation.report.unsupportedInstructions == 0, std::string(what) + ": the repaired table does not translate cleanly");
    Check(FallThroughDispatches(translation.source) == 0, std::string(what) + ": the generated code still transfers to the end of a range");
    for (const auto tail : tails) {
        Check(translation.source.find(FunctionName(tail) + "(ctx); return;") != std::string::npos, std::string(what) + ": the function in front of " + Hex(tail) + " does not call the tail directly");
    }
    Seeds(false);
    const auto plain = rx::DiscoverFunctions(image, image.Functions());
    Check(plain.size() == 2 && FunctionAt(plain, Code) != nullptr && FunctionAt(plain, Code + 0x20) != nullptr, std::string(what) + ": the image changed without the seed switches");
    Seeds(true);
    setenv("RX_NO_TAIL_REPAIR", "1", 1);
    std::string message;
    try {
        const auto broken = rx::DiscoverFunctions(image, image.Functions());
        for (const auto& function : broken) message += " " + Hex(function.address) + "+" + std::to_string(function.size);
    } catch (const std::runtime_error& error) {
        message = error.what();
    }
    unsetenv("RX_NO_TAIL_REPAIR");
    std::printf("  %s, unrepaired: %s\n", what, message.c_str());
    Check(message.find("transfer to code no translated function starts at") != std::string::npos || message.find("empty function") != std::string::npos,
          std::string(what) + ": the invariant accepted the unrepaired table:" + message);
    Seeds(false);
}

}

int main() {
    try {
        CheckRepaired(CutImage(), {Code + 0x40, Code + 0x43}, {{Code, 0x20}, {Code + 0x20, 0x20}, {Code + 0x40, 0x0C}}, {}, "a seed inside the first instruction");
        CheckRepaired(HoleImage(), {Code + 0x40, Code + 0x47}, {{Code, 0x20}, {Code + 0x20, 0x20}, {Code + 0x40, 0x05}, {Code + 0x45, 0x0B}}, {Code + 0x45}, "a seed inside the last instruction");
        CheckRepaired(PaddingImage(), {Code + 0x40, Code + 0x4C}, {{Code, 0x20}, {Code + 0x20, 0x20}, {Code + 0x40, 0x0A}, {Code + 0x4A, 0x0A}}, {Code + 0x4A}, "a seed inside a nop in front of the tail");
        std::printf("rx_tail_dispatch_repair_test: ok\n");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "rx_tail_dispatch_repair_test: %s\n", error.what());
        return 1;
    }
}
