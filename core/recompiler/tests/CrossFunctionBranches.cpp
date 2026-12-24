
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
        path = std::filesystem::temp_directory_path() / ("rx_cross_function_branches_" + std::to_string(::getpid()) + "_" + std::to_string(serial++) + ".elf");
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

constexpr std::uint64_t A = Code + 0x40;
constexpr std::uint64_t G = Code + 0x50;
constexpr std::uint64_t Target = Code + 0x68;
constexpr std::uint64_t After = Code + 0x80;

std::vector<std::uint8_t> BranchImage(std::uint8_t opcode, bool forward) {
    std::vector<std::uint8_t> code;
    code.push_back(0xE8);
    Append(code, Code + 0x20 - (Code + 5), 4);
    code.push_back(0xC3);
    code.resize(0x20, 0xCC);
    code.insert(code.end(), {0xB8, 0x2A, 0x00, 0x00, 0x00, 0xC3});
    code.resize(A - Code, 0xCC);
    code.insert(code.end(), {0x55, 0x48, 0x89, 0xE5});
    std::uint64_t next = A + 4;
    if (opcode == 0x00) {
        code.insert(code.end(), {0x0F, 0x84});
        next += 2;
    } else {
        code.push_back(opcode);
        next += 1;
    }
    Append(code, Target - (next + 4), 4);
    code.insert(code.end(), {0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3});
    code.resize(G - Code, 0x90);
    code.insert(code.end(), {0x48, 0x83, 0xEC, 0x08});
    if (forward) {
        code.insert(code.end(), {0x0F, 0x85});
        Append(code, (Target + 8) - (G + 0xA), 4);
    }
    code.insert(code.end(), {0xB8, 0x02, 0x00, 0x00, 0x00, 0xC3});
    code.resize(0x60, 0x90);
    code.insert(code.end(), {0xB8, 0x03, 0x00, 0x00, 0x00, 0xC3});
    code.resize(Target - Code, 0x90);
    code.insert(code.end(), {0xB8, 0x04, 0x00, 0x00, 0x00});
    if (forward) {
        code.insert(code.end(), {0x90, 0xC3, 0x90});
        code.insert(code.end(), {0xB8, 0x06, 0x00, 0x00, 0x00, 0xC3});
    } else {
        code.push_back(0xC3);
    }
    code.resize(After - Code, 0x90);
    code.insert(code.end(), {0x55, 0x48, 0x89, 0xE5, 0xB8, 0x05, 0x00, 0x00, 0x00, 0xC3});
    code.resize(0xA0, 0xCC);
    return code;
}

void CheckTableStart(const std::vector<rx::ImageSymbol>& functions, const std::vector<std::pair<std::uint64_t, std::uint64_t>>& expected, const char* what) {
    Check(functions.size() == expected.size(), std::string(what) + ": unexpected function count " + std::to_string(functions.size()));
    for (std::size_t index = 0; index < expected.size(); ++index) {
        const auto& symbol = functions[index];
        Check(symbol.size != 0, std::string(what) + ": empty function " + symbol.name);
        if (index != 0) Check(functions[index - 1].address + functions[index - 1].size <= symbol.address, std::string(what) + ": functions overlap or are unsorted");
        const bool size = expected[index].second == 0 || symbol.size == expected[index].second;
        Check(symbol.address == expected[index].first && size,
              std::string(what) + ": function " + std::to_string(index) + " is " + Hex(symbol.address) + "+" + std::to_string(symbol.size) + ", expected " + Hex(expected[index].first) + "+" +
                  std::to_string(expected[index].second));
    }
}

std::string Describe(const std::vector<rx::ImageSymbol>& functions) {
    std::string text;
    for (const auto& symbol : functions) text += " " + Hex(symbol.address) + "+" + std::to_string(symbol.size);
    return text;
}

void CheckCut(const std::vector<std::uint8_t>& bytes, const std::vector<std::pair<std::uint64_t, std::uint64_t>>& expected, bool unrepairedIsCaught, const char* what) {
    const auto image = Load(MakeImage(bytes, {Code}));
    Seeds(true);
    unsetenv("RX_NO_TAIL_REPAIR");
    const auto functions = rx::DiscoverFunctions(image, image.Functions());
    std::printf("  %s, repaired:%s\n", what, Describe(functions).c_str());
    CheckTableStart(functions, expected, what);
    const auto translation = rx::Translate(image, functions, {});
    Check(translation.report.functions == functions.size() && translation.report.unsupportedInstructions == 0, std::string(what) + ": the repaired table does not translate cleanly");
    Check(FallThroughDispatches(translation.source) == 0, std::string(what) + ": the generated code still transfers to the end of a range");
    Check(translation.source.find("rx::Dispatch(ctx, rx_module_base + ") == std::string::npos, std::string(what) + ": the generated code still dispatches to a constant address");
    Check(translation.source.find(FunctionName(Target) + "(ctx);") != std::string::npos, std::string(what) + ": the transfer to " + Hex(Target) + " is not a call of the new entry");
    Seeds(false);
    const auto plain = rx::DiscoverFunctions(image, image.Functions());
    Check(plain.size() == 2 && FunctionAt(plain, Code) != nullptr && FunctionAt(plain, Code + 0x20) != nullptr, std::string(what) + ": the image changed without the seed switches");
    Seeds(true);
    setenv("RX_NO_TAIL_REPAIR", "1", 1);
    std::string message;
    try {
        const auto broken = rx::DiscoverFunctions(image, image.Functions());
        message = "no throw:" + Describe(broken);
    } catch (const std::runtime_error& error) {
        message = error.what();
    }
    unsetenv("RX_NO_TAIL_REPAIR");
    std::printf("  %s, unrepaired: %s\n", what, message.c_str());
    if (unrepairedIsCaught) Check(message.find("into the body of another function") != std::string::npos, std::string(what) + ": the invariant accepted the unrepaired table:" + message);
    else Check(message.find("no throw:") == 0, std::string(what) + ": the entry seeds alone must cut the called target:" + message);
    Seeds(false);
}

}

int main() {
    try {
        const std::vector<std::pair<std::uint64_t, std::uint64_t>> plain = {{Code, 0x20}, {Code + 0x20, 0x20}, {A, 0x10}, {G, Target - G}, {Target, After - Target}, {After, 0}};
        CheckCut(BranchImage(0x00, false), plain, true, "a conditional jump into the next function");
        CheckCut(BranchImage(0xE9, false), plain, true, "a jump into the next function");
        CheckCut(BranchImage(0xE8, false), plain, false, "a call into the next function");
        CheckCut(BranchImage(0x00, true), {{Code, 0x20}, {Code + 0x20, 0x20}, {A, 0x10}, {G, Target - G}, {Target, 8}, {Target + 8, After - Target - 8}, {After, 0}}, true, "a forward branch across the new cut");
        std::printf("rx_cross_function_branches_test: ok\n");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "rx_cross_function_branches_test: %s\n", error.what());
        return 1;
    }
}
