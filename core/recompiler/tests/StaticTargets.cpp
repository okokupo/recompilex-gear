#include "ElfImage.hpp"
#include "Translator.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#include <unistd.h>

namespace {

constexpr std::uint64_t Base = 0x400000;
constexpr std::uint64_t Code = Base + 0x1000;
constexpr std::uint64_t Data = Base + 0x2000;
constexpr std::uint64_t Unwind = Base + 0x4000;
constexpr std::uint64_t CodeBytes = 0xA0;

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

struct Image {
    std::vector<std::uint8_t> code = std::vector<std::uint8_t>(CodeBytes, 0xCC);
    std::vector<std::uint64_t> addends{Code};
    std::map<std::uint64_t, std::uint64_t> qwords;
    std::map<std::uint64_t, std::vector<std::int32_t>> tables;
    std::optional<std::pair<std::uint64_t, std::uint64_t>> frame;
};

void Put(std::vector<std::uint8_t>& code, std::uint64_t offset, std::initializer_list<std::uint8_t> bytes) {
    Check(offset + bytes.size() <= code.size(), "code does not fit");
    std::copy(bytes.begin(), bytes.end(), code.begin() + static_cast<std::ptrdiff_t>(offset));
}

std::vector<std::uint8_t> MakeImage(const Image& image) {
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
    Store(file, 56, image.frame ? 6 : 4, 2);
    Store(file, 58, 64, 2);
    Store(file, 60, 7, 2);
    Store(file, 62, 6, 2);
    Store(file, 64, 1, 4);
    Store(file, 68, 5, 4);
    Store(file, 80, Base, 8);
    Store(file, 88, Base, 8);
    Store(file, 96, 0x1000 + image.code.size(), 8);
    Store(file, 104, 0x1000 + image.code.size(), 8);
    Store(file, 112, 0x1000, 8);
    file.insert(file.end(), image.code.begin(), image.code.end());

    const std::uint64_t symbolTable = file.size();
    file.resize(file.size() + 3 * 24, 0);
    const std::uint64_t symbols[2][2] = {{Code, 0x20}, {Code + 0x20, 0x20}};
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
    Store(file, headers + 64 + 32, image.code.size(), 8);
    Store(file, headers + 64 + 48, 16, 8);
    Store(file, headers + 2 * 64 + 4, 1, 4);
    Store(file, headers + 2 * 64 + 8, 3, 8);
    Store(file, headers + 3 * 64 + 4, 1, 4);
    Store(file, headers + 3 * 64 + 8, 0x19, 8);
    Store(file, headers + 3 * 64 + 24, 0x3100, 8);
    Store(file, headers + 3 * 64 + 32, image.addends.size() * 24, 8);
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

    file.resize(0x3000, 0);
    for (const auto& [offset, value] : image.qwords) Store(file, 0x2000 + offset, value, 8);
    for (const auto& [offset, entries] : image.tables) {
        for (std::size_t index = 0; index < entries.size(); ++index) Store(file, 0x2000 + offset + 4 * index, static_cast<std::uint64_t>(static_cast<std::int64_t>(entries[index])), 4);
    }
    file.resize(0x3150, 0);
    const std::uint64_t dynamic[4][2] = {{7, Base + 0x3100}, {8, image.addends.size() * 24}, {9, 24}, {0, 0}};
    for (std::size_t index = 0; index < 4; ++index) {
        Store(file, 0x3000 + 16 * index, dynamic[index][0], 8);
        Store(file, 0x3000 + 16 * index + 8, dynamic[index][1], 8);
    }
    for (std::size_t index = 0; index < image.addends.size(); ++index) {
        Store(file, 0x3100 + 24 * index, Base + 0x2000 + 8 * index, 8);
        Store(file, 0x3100 + 24 * index + 8, 8, 8);
        Store(file, 0x3100 + 24 * index + 16, image.addends[index], 8);
    }
    Store(file, 64 + 56, 1, 4);
    Store(file, 64 + 56 + 4, 6, 8);
    Store(file, 64 + 56 + 8, 0x2000, 8);
    Store(file, 64 + 56 + 16, Data, 8);
    Store(file, 64 + 56 + 24, Data, 8);
    Store(file, 64 + 56 + 32, 0x1000, 8);
    Store(file, 64 + 56 + 40, 0x1000, 8);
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
    if (image.frame) {
        const std::uint64_t header = Unwind;
        const std::uint64_t cie = Unwind + 0x40;
        const std::uint64_t fde = Unwind + 0x60;
        file.resize(0x4000, 0);
        std::vector<std::uint8_t> eh_frame;
        eh_frame.push_back(1);
        eh_frame.push_back(0x1B);
        eh_frame.push_back(0x03);
        eh_frame.push_back(0x3B);
        Append(eh_frame, static_cast<std::uint64_t>(static_cast<std::int64_t>(static_cast<std::int64_t>(cie) - static_cast<std::int64_t>(header))), 4);
        Append(eh_frame, 1, 4);
        Append(eh_frame, static_cast<std::uint64_t>(static_cast<std::int64_t>(static_cast<std::int64_t>(image.frame->first) - static_cast<std::int64_t>(header))), 4);
        Append(eh_frame, static_cast<std::uint64_t>(static_cast<std::int64_t>(static_cast<std::int64_t>(fde) - static_cast<std::int64_t>(header))), 4);
        eh_frame.resize(0x40);
        Append(eh_frame, 13, 4);
        Append(eh_frame, 0, 4);
        eh_frame.push_back(1);
        eh_frame.insert(eh_frame.end(), {'z', 'R', 0});
        eh_frame.push_back(0x01);
        eh_frame.push_back(0x78);
        eh_frame.push_back(0x10);
        eh_frame.push_back(0x01);
        eh_frame.push_back(0x3B);
        eh_frame.resize(0x60);
        Append(eh_frame, 12, 4);
        Append(eh_frame, static_cast<std::uint32_t>(fde + 4 - cie), 4);
        Append(eh_frame, static_cast<std::uint64_t>(static_cast<std::int64_t>(static_cast<std::int64_t>(image.frame->first) - static_cast<std::int64_t>(header))), 4);
        Append(eh_frame, image.frame->second, 4);
        eh_frame.resize(0x1000, 0);
        file.insert(file.end(), eh_frame.begin(), eh_frame.end());
        Store(file, 64 + 4 * 56, 1, 4);
        Store(file, 64 + 4 * 56 + 4, 4, 8);
        Store(file, 64 + 4 * 56 + 8, 0x4000, 8);
        Store(file, 64 + 4 * 56 + 16, Unwind, 8);
        Store(file, 64 + 4 * 56 + 24, Unwind, 8);
        Store(file, 64 + 4 * 56 + 32, 0x1000, 8);
        Store(file, 64 + 4 * 56 + 40, 0x1000, 8);
        Store(file, 64 + 4 * 56 + 48, 0x1000, 8);
        Store(file, 64 + 5 * 56, 0x6474E550, 4);
        Store(file, 64 + 5 * 56 + 8, 0x4000, 8);
        Store(file, 64 + 5 * 56 + 16, Unwind, 8);
        Store(file, 64 + 5 * 56 + 24, Unwind, 8);
        Store(file, 64 + 5 * 56 + 32, 0x20, 8);
    }
    return file;
}

class TemporaryFile {
public:
    explicit TemporaryFile(const std::vector<std::uint8_t>& bytes) {
        path = std::filesystem::temp_directory_path() / ("rx_static_targets_" + std::to_string(::getpid()) + "_" + std::to_string(serial++) + ".elf");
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

rx::ElfImage Load(const Image& image) {
    TemporaryFile file(MakeImage(image));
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

std::string Describe(const std::vector<rx::ImageSymbol>& functions) {
    std::string text;
    for (const auto& symbol : functions) text += " " + Hex(symbol.address) + "+" + std::to_string(symbol.size);
    return text;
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

std::string Discover(const Image& image, std::vector<rx::ImageSymbol>& functions) {
    functions.clear();
    const auto loaded = Load(image);
    unsetenv("RX_NO_TAIL_REPAIR");
    Seeds(true);
    try {
        functions = rx::DiscoverFunctions(loaded, loaded.Functions());
    } catch (const std::runtime_error& error) {
        return error.what();
    }
    return "no throw:" + Describe(functions);
}

void ExpectTable(const Image& image, const std::vector<std::pair<std::uint64_t, std::uint64_t>>& expected, const char* what) {
    std::vector<rx::ImageSymbol> functions;
    const auto outcome = Discover(image, functions);
    std::printf("  %s, repaired: %s\n", what, outcome.c_str());
    Check(outcome.starts_with("no throw:"), std::string(what) + ": discovery refused the image: " + outcome);
    Check(functions.size() == expected.size(), std::string(what) + ": unexpected function count " + std::to_string(functions.size()) + " (" + outcome + ")");
    for (std::size_t index = 0; index < expected.size(); ++index) {
        Check(functions[index].address == expected[index].first && (expected[index].second == 0 || functions[index].size == expected[index].second),
              std::string(what) + ": function " + std::to_string(index) + " is " + Hex(functions[index].address) + "+" + std::to_string(functions[index].size) + ", expected " +
                  Hex(expected[index].first) + "+" + std::to_string(expected[index].second));
    }
}

void ExpectRefusal(const Image& image, const char* phrase, const char* what) {
    std::vector<rx::ImageSymbol> functions;
    const auto outcome = Discover(image, functions);
    std::printf("  %s: %s\n", what, outcome.c_str());
    Check(!outcome.starts_with("no throw:"), std::string(what) + ": the invariant accepted the image:" + outcome);
    Check(outcome.find(phrase) != std::string::npos, std::string(what) + ": the refusal does not name the violation '" + phrase + "': " + outcome);
}

void ExpectRefusalWithoutRepair(const Image& image, const char* phrase, const char* what) {
    const auto loaded = Load(image);
    setenv("RX_NO_TAIL_REPAIR", "1", 1);
    std::string outcome;
    try {
        const auto broken = rx::DiscoverFunctions(loaded, loaded.Functions());
        outcome = "no throw:" + Describe(broken);
    } catch (const std::runtime_error& error) {
        outcome = error.what();
    }
    unsetenv("RX_NO_TAIL_REPAIR");
    std::printf("  %s, unrepaired: %s\n", what, outcome.c_str());
    Check(outcome.find(phrase) != std::string::npos, std::string(what) + ": the invariant accepted the unrepaired table: " + outcome);
}

Image EntryImage() {
    Image image;
    Put(image.code, 0x00, {0xB8, 0x2A, 0x00, 0x00, 0x00, 0xC3});
    Put(image.code, 0x20, {0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3});
    return image;
}

constexpr std::uint64_t TableA = 0x100;

Image SwitchImage() {
    auto image = EntryImage();
    Put(image.code, 0x40, {0x55, 0x48, 0x89, 0xE5});
    Put(image.code, 0x44, {0xBA, 0x00, 0x00, 0x00, 0x00});
    Put(image.code, 0x49, {0x83, 0xFA, 0x02});
    Put(image.code, 0x4C, {0x77, 0x10});
    const std::uint64_t next = Code + 0x55;
    const std::int64_t displacement = static_cast<std::int64_t>(Data + TableA) - static_cast<std::int64_t>(next);
    Put(image.code, 0x4E, {0x48, 0x8D, 0x35});
    Store(image.code, 0x51, static_cast<std::uint64_t>(displacement), 4);
    Put(image.code, 0x55, {0x48, 0x63, 0x14, 0x96});
    Put(image.code, 0x59, {0x48, 0x01, 0xF2});
    Put(image.code, 0x5C, {0xFF, 0xE2});
    Put(image.code, 0x5E, {0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3});
    Put(image.code, 0x64, {0xB8, 0x09, 0x00, 0x00, 0x00, 0xC3});
    Put(image.code, 0x70, {0x48, 0x83, 0xEC, 0x08});
    Put(image.code, 0x74, {0xB8, 0x02, 0x00, 0x00, 0x00});
    Put(image.code, 0x79, {0xC3});
    Put(image.code, 0x80, {0x55, 0x48, 0x89, 0xE5, 0xB8, 0x03, 0x00, 0x00, 0x00, 0xC3});
    const auto relative = [&](std::uint64_t target) { return static_cast<std::int32_t>(static_cast<std::int64_t>(target) - static_cast<std::int64_t>(Data + TableA)); };
    image.tables[TableA] = {relative(Code + 0x5E), relative(Code + 0x79), relative(Code + 0x64)};
    return image;
}

Image LoopImage() {
    auto image = EntryImage();
    Put(image.code, 0x40, {0x55, 0x48, 0x89, 0xE5});
    Put(image.code, 0x44, {0xBA, 0x00, 0x00, 0x00, 0x00});
    Put(image.code, 0x49, {0xFF, 0xC2});
    Put(image.code, 0x4B, {0x83, 0xFA, 0x08});
    Put(image.code, 0x4E, {0x74, 0x10});
    const std::int64_t displacement = static_cast<std::int64_t>(Data + TableA) - static_cast<std::int64_t>(Code + 0x57);
    Put(image.code, 0x50, {0x48, 0x8D, 0x35});
    Store(image.code, 0x53, static_cast<std::uint64_t>(displacement), 4);
    Put(image.code, 0x57, {0x48, 0x63, 0x14, 0x96});
    Put(image.code, 0x5B, {0x48, 0x01, 0xF2});
    Put(image.code, 0x5E, {0xFF, 0xE2});
    Put(image.code, 0x60, {0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3});
    Put(image.code, 0x66, {0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90});
    Put(image.code, 0x6E, {0xB8, 0x09, 0x00, 0x00, 0x00, 0xC3});
    const auto relative = [&](std::uint64_t target) { return static_cast<std::int32_t>(static_cast<std::int64_t>(target) - static_cast<std::int64_t>(Data + TableA)); };
    std::vector<std::int32_t> entries;
    for (std::uint64_t index = 0; index < 8; ++index) entries.push_back(relative(Code + 0x66 + index));
    entries.push_back(relative(Code + 0x4C));
    entries.push_back(relative(Code + 0x4D));
    image.tables[TableA] = entries;
    return image;
}

Image GapImage() {
    auto image = EntryImage();
    Put(image.code, 0x40, {0x0F, 0x1F, 0x80, 0x00, 0x00, 0x00, 0x00});
    Put(image.code, 0x48, {0x55, 0x48, 0x89, 0xE5, 0xB8, 0x03, 0x00, 0x00, 0x00, 0xC3});
    Put(image.code, 0x55, {0xB8, 0x07, 0x00, 0x00, 0x00, 0xC3});
    Put(image.code, 0x80, {0x55, 0x48, 0x89, 0xE5, 0xB8, 0x04, 0x00, 0x00, 0x00, 0xC3});
    return image;
}

Image FlagsImage() {
    auto image = EntryImage();
    Put(image.code, 0x40, {0x55, 0x48, 0x89, 0xE5});
    Put(image.code, 0x44, {0x83, 0xF8, 0x05});
    Put(image.code, 0x47, {0x0F, 0x84});
    Store(image.code, 0x49, static_cast<std::uint64_t>(static_cast<std::int64_t>(Code + 0x64) - static_cast<std::int64_t>(Code + 0x4D)), 4);
    Put(image.code, 0x4D, {0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3});
    Put(image.code, 0x60, {0x48, 0x83, 0xEC, 0x08});
    Put(image.code, 0x64, {0x75, 0x05});
    Put(image.code, 0x66, {0xB8, 0x02, 0x00, 0x00, 0x00});
    Put(image.code, 0x6B, {0xC3});
    return image;
}

void CheckFlagsCarried() {
    const auto image = Load(FlagsImage());
    unsetenv("RX_NO_TAIL_REPAIR");
    const auto functions = rx::DiscoverFunctions(image, image.Functions());
    const auto entry = FunctionAt(functions, Code + 0x64);
    Check(entry != nullptr, "the flags target is not an entry");
    const auto translation = rx::Translate(image, functions, {});
    Check(translation.report.unsupportedInstructions == 0, "the flags image does not translate cleanly");
    const auto transfer = translation.source.find(std::format("{}(ctx); return;", FunctionName(Code + 0x64)));
    Check(transfer != std::string::npos, " the conditional transfer to the flags target is not a call of the new entry");
    const auto line = translation.source.rfind('\n', transfer);
    const auto prefix = translation.source.substr(line, transfer - line);
    Check(prefix.find("ctx->rflags = (ctx->rflags & ~0x8D5ull)") != std::string::npos, "the transfer does not store the guest flags into the context: " + prefix);
    const auto body = translation.source.find(std::format("void {}(rx::GuestContext* ctx) {{", FunctionName(Code + 0x64)));
    Check(body != std::string::npos, "the flags entry is not translated");
    const auto prologue = translation.source.substr(body, translation.source.find("if (", body) - body);
    Check(prologue.find("flags.zf = (ctx->rflags & 0x40) != 0") != std::string::npos, "the entry does not load the guest flags from the context: " + prologue);
}

Image PointerImage() {
    auto image = EntryImage();
    Put(image.code, 0x40, {0x55, 0x48, 0x89, 0xE5, 0xB8, 0x03, 0x00, 0x00, 0x00, 0xC3});
    Put(image.code, 0x4D, {0xB8, 0x07, 0x00, 0x00, 0x00});
    Put(image.code, 0x52, {0xE9});
    Store(image.code, 0x53, static_cast<std::uint64_t>(static_cast<std::int64_t>(Code + 0x4D) - static_cast<std::int64_t>(Code + 0x57)), 4);
    Put(image.code, 0x80, {0x55, 0x48, 0x89, 0xE5, 0xB8, 0x04, 0x00, 0x00, 0x00, 0xC3});
    return image;
}

Image BodyImage() {
    auto image = EntryImage();
    Put(image.code, 0x40, {0x55, 0x48, 0x89, 0xE5, 0xB8, 0x05, 0x00, 0x00, 0x00, 0xC3});
    Put(image.code, 0x60, {0x48, 0x83, 0xEC, 0x08});
    Put(image.code, 0x64, {0xB8, 0x02, 0x00, 0x00, 0x00});
    Put(image.code, 0x69, {0xC3});
    return image;
}

}

int main() {
    try {
        Seeds(true);
        ExpectTable(SwitchImage(), {{Code, 0x20}, {Code + 0x20, 0x20}, {Code + 0x40, 0x2A}, {Code + 0x70, 0x09}, {Code + 0x79, 0x01}, {Code + 0x80, 0x0A}}, "a jump-table entry inside the next function");
        ExpectRefusalWithoutRepair(SwitchImage(), "jump-table entries: 1 / 0 / 0", "a jump-table entry inside the next function");
        ExpectTable(LoopImage(), {{Code, 0x20}, {Code + 0x20, 0x20}, {Code + 0x40, 0x34}}, "a loop bound in front of a jump table");
        ExpectTable(GapImage(), {{Code, 0x20}, {Code + 0x20, 0x20}, {Code + 0x48, 0x0A}, {Code + 0x55, 0x06}, {Code + 0x80, 0x0A}}, "uncovered code between functions");
        ExpectRefusalWithoutRepair(GapImage(), "code gaps without a function: 1", "uncovered code between functions");
        {
            auto image = BodyImage();
            Put(image.code, 0x44, {0xE9});
            Store(image.code, 0x45, static_cast<std::uint64_t>(static_cast<std::int64_t>(Code + 0x66) - static_cast<std::int64_t>(Code + 0x49)), 4);
            ExpectRefusal(image, "1 to a location that is not an instruction start", "a direct transfer into the middle of an instruction (I1)");
        }
        {
            auto image = PointerImage();
            image.addends = {Code, Code + 0x52};
            ExpectRefusal(image, "relative relocations to a non-entry: 1", "a data pointer in a relative relocation that is not an entry (I2)");
        }
        {
            auto image = BodyImage();
            image.frame = {Code + 0x66, 4};
            ExpectRefusal(image, "unwind frames not matching a function: 1", "an unwind frame that starts inside an instruction (I3)");
        }
        {
            auto image = BodyImage();
            image.frame = {Code + 0x60, 4};
            ExpectRefusal(image, "unwind frames not matching a function: 1", "an unwind frame that ends inside a function (I3)");
        }
        {
            auto image = PointerImage();
            image.addends = {};
            image.qwords[0x40] = Code + 0x52;
            ExpectRefusal(image, "raw pointers to a non-entry: 1", "a raw data pointer that is not an entry (I5)");
        }
        {
            auto image = BodyImage();
            image.frame = {Code + 0x60, 0x0A};
            std::vector<rx::ImageSymbol> functions;
            const auto outcome = Discover(image, functions);
            std::printf("  a matching unwind frame: %s\n", outcome.c_str());
            Check(outcome.starts_with("no throw:"), std::string("an unwind frame that matches a function was refused: ") + outcome);
        }
        CheckFlagsCarried();
        Seeds(false);
        std::printf("rx_static_targets_test: ok\n");
        return 0;
    } catch (const std::exception& error) {
        Seeds(false);
        std::fprintf(stderr, "rx_static_targets_test: %s\n", error.what());
        return 1;
    }
}
