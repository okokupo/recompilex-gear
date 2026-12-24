#include "ElfImage.hpp"
#include "Translator.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace {

constexpr std::uint64_t Base = 0x400000;
constexpr std::uint64_t Code = Base + 0x1000;
constexpr std::uint64_t EntryBytes = 0x20;
constexpr std::uint64_t HelperBytes = 8;
constexpr std::uint64_t OversizedFunctionBytes = 1ull << 20;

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
    std::vector<std::uint8_t> file;
    std::uint64_t worker = 0;
    std::uint64_t blob = 0;
    std::uint64_t helper = 0;
    std::uint64_t end = 0;
    std::uint64_t island = 0;
    std::uint64_t stray = 0;
    std::uint64_t ghost = 0;
    std::uint64_t tablejump = 0;
    std::uint64_t plt = 0;
    std::uint64_t thunk = 0;
    std::uint64_t merged = 0;
    std::uint64_t zero = 0;
    std::uint64_t body = 0;
    std::uint64_t caller = 0;
    std::uint64_t swallowed = 0;
    std::uint64_t trap = 0;
    std::uint64_t taken = 0;
    std::uint64_t direct = 0;
    std::uint64_t paddedless = 0;
    std::uint64_t glued = 0;
    std::uint64_t clustered = 0;
    std::uint64_t handlers = 0;
    std::uint64_t switching = 0;
    std::uint64_t kase = 0;
};

Image MakeImage(bool indirect, std::uint64_t blobBytes) {
    std::vector<std::uint8_t> code;
    const auto address = [&code]() { return Code + code.size(); };
    std::vector<std::size_t> callSites;
    const auto call = [&](std::uint64_t target) {
        if (target == 0) callSites.push_back(code.size() + 1);
        code.push_back(0xE8);
        Append(code, target - (address() + 4), 4);
    };
    call(Code + 0x20);
    code.push_back(0xC3);
    code.resize(0x20, 0xCC);
    Image image;
    image.worker = address();
    if (indirect) {
        code.push_back(0xFF);
        code.push_back(0xE0);
        code.push_back(0xB8);
        Append(code, 1, 4);
        call(0);
        code.push_back(0xC3);
        code.push_back(0xB8);
        Append(code, 2, 4);
        code.push_back(0xC3);
    } else {
        code.insert(code.end(), {0x48, 0x31, 0xC0});
        call(0);
        code.push_back(0xC3);
    }
    code.resize(0x40, 0xCC);
    image.blob = address();
    code.resize(code.size() + blobBytes, 0x00);
    image.helper = address();
    code.insert(code.end(), {0x48, 0x83, 0xC0, 0x01, 0xC3});
    code.resize(code.size() + HelperBytes - 5, 0xCC);
    image.end = address();
    for (const std::size_t site : callSites) Store(code, site, image.helper - (Code + site + 4), 4);

    auto& file = image.file;
    file.assign(0x1000, 0);
    const std::uint8_t ident[16] = {0x7F, 'E', 'L', 'F', 2, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    std::copy(ident, ident + 16, file.begin());
    Store(file, 16, 2, 2);
    Store(file, 18, 62, 2);
    Store(file, 20, 1, 4);
    Store(file, 24, Code, 8);
    Store(file, 32, 64, 8);
    Store(file, 52, 64, 2);
    Store(file, 54, 56, 2);
    Store(file, 56, 1, 2);
    Store(file, 58, 64, 2);
    Store(file, 60, 5, 2);
    Store(file, 62, 4, 2);
    Store(file, 64, 1, 4);
    Store(file, 68, 5, 4);
    Store(file, 80, Base, 8);
    Store(file, 88, Base, 8);
    Store(file, 96, 0x1000 + code.size(), 8);
    Store(file, 104, 0x1000 + code.size(), 8);
    Store(file, 112, 0x1000, 8);
    file.insert(file.end(), code.begin(), code.end());

    const std::uint64_t symbolTable = file.size();
    file.resize(file.size() + 48, 0);
    Store(file, symbolTable + 24, 1, 4);
    file[symbolTable + 24 + 4] = 0x12;
    Store(file, symbolTable + 24 + 6, 1, 2);
    Store(file, symbolTable + 32, Code, 8);
    Store(file, symbolTable + 40, EntryBytes, 8);
    const std::uint64_t strings = file.size();
    const std::string names = std::string("\0rx_entry\0", sizeof("\0rx_entry\0") - 1);
    file.insert(file.end(), names.begin(), names.end());
    const std::uint64_t sectionNames = file.size();
    const std::string sections = std::string("\0.text\0.symtab\0.strtab\0.shstrtab\0", sizeof("\0.text\0.symtab\0.strtab\0.shstrtab\0") - 1);
    file.insert(file.end(), sections.begin(), sections.end());
    file.resize((file.size() + 7) & ~std::uint64_t{7}, 0);
    const std::uint64_t headers = file.size();
    file.resize(file.size() + 5 * 64, 0);
    Store(file, headers + 64 + 4, 1, 4);
    Store(file, headers + 64 + 8, 6, 8);
    Store(file, headers + 64 + 16, Code, 8);
    Store(file, headers + 64 + 24, 0x1000, 8);
    Store(file, headers + 64 + 32, code.size(), 8);
    Store(file, headers + 64 + 48, 16, 8);
    Store(file, headers + 128 + 4, 2, 4);
    Store(file, headers + 128 + 24, symbolTable, 8);
    Store(file, headers + 128 + 32, 48, 8);
    Store(file, headers + 128 + 40, 3, 4);
    Store(file, headers + 128 + 44, 1, 4);
    Store(file, headers + 128 + 56, 24, 8);
    Store(file, headers + 192 + 4, 3, 4);
    Store(file, headers + 192 + 24, strings, 8);
    Store(file, headers + 192 + 32, names.size(), 8);
    Store(file, headers + 256 + 4, 3, 4);
    Store(file, headers + 256 + 24, sectionNames, 8);
    Store(file, headers + 256 + 32, sections.size(), 8);
    Store(file, 40, headers, 8);
    return image;
}

Image MakeForcedCutImage() {
    std::vector<std::uint8_t> code;
    const auto address = [&code]() { return Code + code.size(); };
    code.push_back(0xE8);
    Append(code, 0, 4);
    const std::size_t workerCall = code.size() - 5;
    code.push_back(0xE8);
    Append(code, 0, 4);
    const std::size_t entryCall = code.size() - 5;
    code.push_back(0xC3);
    code.resize(0x20, 0xCC);
    Image image;
    image.worker = address();
    constexpr std::uint64_t BodyBytes = 70 * 1024;
    code.resize(code.size() + BodyBytes, 0x90);
    code.push_back(0xE9);
    Append(code, image.worker - (address() + 4), 4);
    image.end = address();
    code.resize(code.size() + 0x10, 0xCC);
    image.blob = address();
    code.resize(code.size() + OversizedFunctionBytes + 0x1000, 0x00);
    image.helper = address();
    code.insert(code.end(), {0x48, 0xFF, 0xC0, 0xC3});
    Store(code, workerCall + 1, image.worker - (Code + workerCall + 5), 4);
    Store(code, entryCall + 1, image.helper - (Code + entryCall + 5), 4);

    auto& file = image.file;
    file.assign(0x1000, 0);
    const std::uint8_t ident[16] = {0x7F, 'E', 'L', 'F', 2, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    std::copy(ident, ident + 16, file.begin());
    Store(file, 16, 2, 2);
    Store(file, 18, 62, 2);
    Store(file, 20, 1, 4);
    Store(file, 24, Code, 8);
    Store(file, 32, 64, 8);
    Store(file, 52, 64, 2);
    Store(file, 54, 56, 2);
    Store(file, 56, 1, 2);
    Store(file, 58, 64, 2);
    Store(file, 60, 5, 2);
    Store(file, 62, 4, 2);
    Store(file, 64, 1, 4);
    Store(file, 68, 5, 4);
    Store(file, 80, Base, 8);
    Store(file, 88, Base, 8);
    Store(file, 96, 0x1000 + code.size(), 8);
    Store(file, 104, 0x1000 + code.size(), 8);
    Store(file, 112, 0x1000, 8);
    file.insert(file.end(), code.begin(), code.end());
    const std::uint64_t symbolTable = file.size();
    file.resize(file.size() + 48, 0);
    Store(file, symbolTable + 24, 1, 4);
    file[symbolTable + 24 + 4] = 0x12;
    Store(file, symbolTable + 24 + 6, 1, 2);
    Store(file, symbolTable + 32, Code, 8);
    Store(file, symbolTable + 40, EntryBytes, 8);
    const std::uint64_t strings = file.size();
    const std::string names = std::string("\0rx_entry\0", sizeof("\0rx_entry\0") - 1);
    file.insert(file.end(), names.begin(), names.end());
    const std::uint64_t sectionNames = file.size();
    const std::string sections = std::string("\0.text\0.symtab\0.strtab\0.shstrtab\0", sizeof("\0.text\0.symtab\0.strtab\0.shstrtab\0") - 1);
    file.insert(file.end(), sections.begin(), sections.end());
    file.resize((file.size() + 7) & ~std::uint64_t{7}, 0);
    const std::uint64_t headers = file.size();
    file.resize(file.size() + 5 * 64, 0);
    Store(file, headers + 64 + 4, 1, 4);
    Store(file, headers + 64 + 8, 6, 8);
    Store(file, headers + 64 + 16, Code, 8);
    Store(file, headers + 64 + 24, 0x1000, 8);
    Store(file, headers + 64 + 32, code.size(), 8);
    Store(file, headers + 64 + 48, 16, 8);
    Store(file, headers + 128 + 4, 2, 4);
    Store(file, headers + 128 + 24, symbolTable, 8);
    Store(file, headers + 128 + 32, 48, 8);
    Store(file, headers + 128 + 40, 3, 4);
    Store(file, headers + 128 + 44, 1, 4);
    Store(file, headers + 128 + 56, 24, 8);
    Store(file, headers + 192 + 4, 3, 4);
    Store(file, headers + 192 + 24, strings, 8);
    Store(file, headers + 192 + 32, names.size(), 8);
    Store(file, headers + 256 + 4, 3, 4);
    Store(file, headers + 256 + 24, sectionNames, 8);
    Store(file, headers + 256 + 32, sections.size(), 8);
    Store(file, 40, headers, 8);
    return image;
}

Image MakeSeedImage(std::vector<std::uint64_t>& table, bool extended = false) {
    std::vector<std::uint8_t> code;
    const auto address = [&code]() { return Code + code.size(); };
    code.push_back(0xE8);
    Append(code, 0, 4);
    const std::size_t entryCall = code.size() - 5;
    code.push_back(0xC3);
    code.resize(0x20, 0xCC);
    Image image;
    const std::uint64_t direct = address();
    code.insert(code.end(), {0x55, 0x48, 0x89, 0xE5, 0x31, 0xC0});
    code.push_back(0xE8);
    Append(code, 0, 4);
    const std::size_t directCall = code.size() - 5;
    code.insert(code.end(), {0x5D, 0xC3});
    code.resize(0x40, 0xCC);
    image.worker = address();
    code.insert(code.end(), {0xB8, 0x2A, 0x00, 0x00, 0x00, 0xC3});
    code.resize(0x60, 0xCC);
    image.helper = address();
    code.insert(code.end(), {0x55, 0x48, 0x89, 0xE5, 0xB8, 0x03, 0x00, 0x00, 0x00, 0x5D, 0xC3});
    code.resize(0x80, 0xCC);
    image.blob = address();
    code.insert(code.end(), {0x06, 0x07, 0x06, 0x07, 0x06, 0x07, 0x06, 0x07, 0x06, 0x07, 0x06, 0x07, 0x06, 0x07, 0x06, 0x07});
    code.resize(0x90, 0xCC);
    image.end = address();
    code.insert(code.end(), {0x48, 0x89, 0xC8, 0x48, 0x89, 0xC8, 0x48, 0x89, 0xC8, 0x0F, 0x0B});
    code.resize(0xA0, 0xCC);
    const std::uint64_t relocated = address();
    code.insert(code.end(), {0xB8, 0x05, 0x00, 0x00, 0x00, 0xC3});
    code.resize(0xC0, 0xCC);
    const std::uint64_t tail = address();
    code.insert(code.end(), {0x48, 0xFF, 0xC0, 0xC3});
    code.resize(0x100, 0xCC);
    if (extended) {
        image.island = address();
        code.insert(code.end(), {0x55, 0x48, 0x89, 0xE5, 0x85, 0xFF, 0x74, 0x08, 0x31, 0xC0, 0x5D, 0xC3});
        code.resize(0x110, 0xCC);
        code.insert(code.end(), {0xB8, 0x01, 0x00, 0x00, 0x00, 0x5D, 0xC3});
        code.resize(0x120, 0xCC);
        image.stray = address();
        code.insert(code.end(), {0xB8, 0x07, 0x00, 0x00, 0x00, 0xC3});
        code.resize(0x130, 0xCC);
        image.ghost = address();
        code.insert(code.end(), {0xB8, 0x08, 0x00, 0x00, 0x00, 0xC3});
        code.resize(0x140, 0xCC);
        image.tablejump = address();
        code.insert(code.end(), {0x55, 0x48, 0x89, 0xE5, 0x31, 0xC0, 0xFF, 0x24, 0xC5, 0x00, 0x00, 0x00, 0x00, 0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3, 0xB8, 0x02, 0x00, 0x00, 0x00, 0xC3});
        code.resize(0x160, 0xCC);
        image.plt = address();
        code.insert(code.end(), {0xFF, 0x25});
        Append(code, Base + 0x2400 - (address() + 4), 4);
        code.insert(code.end(), {0x68, 0x00, 0x00, 0x00, 0x00, 0xE9});
        Append(code, 0, 4);
        code.resize(0x180, 0xCC);
        image.thunk = address();
        code.insert(code.end(), {0x55, 0x48, 0x89, 0xE5, 0xE8});
        Append(code, image.plt - (address() + 4), 4);
        code.insert(code.end(), {0x0F, 0x0B});
        code.resize(0x1A0, 0xCC);
    }
    Store(code, entryCall + 1, direct - (Code + entryCall + 5), 4);
    Store(code, directCall + 1, tail - (Code + directCall + 5), 4);
    table = {image.worker, image.blob, image.end, 0, direct};
    if (extended) table.insert(table.end(), {image.island, image.stray, image.tablejump});

    auto& file = image.file;
    file.assign(0x1000, 0);
    const std::uint8_t ident[16] = {0x7F, 'E', 'L', 'F', 2, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    std::copy(ident, ident + 16, file.begin());
    Store(file, 16, 2, 2);
    Store(file, 18, 62, 2);
    Store(file, 20, 1, 4);
    Store(file, 24, Code, 8);
    Store(file, 32, 64, 8);
    Store(file, 52, 64, 2);
    Store(file, 54, 56, 2);
    Store(file, 58, 64, 2);
    Store(file, 60, 5, 2);
    Store(file, 62, 4, 2);
    Store(file, 64, 1, 4);
    Store(file, 68, 5, 4);
    Store(file, 80, Base, 8);
    Store(file, 88, Base, 8);
    Store(file, 96, 0x1000 + code.size(), 8);
    Store(file, 104, 0x1000 + code.size(), 8);
    Store(file, 112, 0x1000, 8);
    file.insert(file.end(), code.begin(), code.end());
    const std::uint64_t symbolTable = file.size();
    file.resize(file.size() + 4 * 24, 0);
    const std::uint64_t symbols[3][2] = {{Code, EntryBytes}, {direct, 0x20}, {tail, 0x40}};
    const std::uint64_t relocations[7][3] = {{Base + 0x2000, 8, image.worker},
                                             {Base + 0x2008, 8, relocated},
                                             {Base + 0x2010, 8, image.end},
                                             {Base + 0x2018, 8, image.thunk},
                                             {Base + 0x2020, 8, image.island},
                                             {Base + 0x2028, 8, image.stray},
                                             {Base + 0x2030, 8, image.tablejump}};
    const std::size_t relocationCount = extended ? 7 : 3;
    const std::uint64_t symbolNames[3] = {1, 10, 20};
    for (std::size_t index = 0; index < 3; ++index) {
        Store(file, symbolTable + 24 * (index + 1), symbolNames[index], 4);
        Store(file, symbolTable + 24 * (index + 1) + 4, 0x12, 4);
        Store(file, symbolTable + 24 * (index + 1) + 6, 1, 2);
        Store(file, symbolTable + 24 * (index + 1) + 8, symbols[index][0], 8);
        Store(file, symbolTable + 24 * (index + 1) + 16, symbols[index][1], 8);
    }
    const std::uint64_t strings = file.size();
    const std::string names = std::string("\0rx_entry\0rx_direct\0rx_tail\0", sizeof("\0rx_entry\0rx_direct\0rx_tail\0") - 1);
    file.insert(file.end(), names.begin(), names.end());
    const std::uint64_t sectionNames = file.size();
    const std::string sections = std::string("\0.text\0.symtab\0.strtab\0.shstrtab\0", sizeof("\0.text\0.symtab\0.strtab\0.shstrtab\0") - 1);
    file.insert(file.end(), sections.begin(), sections.end());
    file.resize((file.size() + 7) & ~std::uint64_t{7}, 0);
    const std::uint64_t headers = file.size();
    file.resize(file.size() + 5 * 64, 0);
    Store(file, headers + 64 + 4, 1, 4);
    Store(file, headers + 64 + 8, 6, 8);
    Store(file, headers + 64 + 16, Code, 8);
    Store(file, headers + 64 + 24, 0x1000, 8);
    Store(file, headers + 64 + 32, code.size(), 8);
    Store(file, headers + 64 + 48, 16, 8);
    Store(file, headers + 128 + 4, 2, 4);
    Store(file, headers + 128 + 24, symbolTable, 8);
    Store(file, headers + 128 + 32, 4 * 24, 8);
    Store(file, headers + 128 + 40, 3, 4);
    Store(file, headers + 128 + 44, 1, 4);
    Store(file, headers + 128 + 56, 24, 8);
    Store(file, headers + 192 + 4, 3, 4);
    Store(file, headers + 192 + 24, strings, 8);
    Store(file, headers + 192 + 32, names.size(), 8);
    Store(file, headers + 256 + 4, 3, 4);
    Store(file, headers + 256 + 24, sectionNames, 8);
    Store(file, headers + 256 + 32, sections.size(), 8);
    Store(file, 40, headers, 8);
    file.resize(0x2000 + table.size() * 8, 0);
    for (std::size_t index = 0; index < table.size(); ++index) Store(file, 0x2000 + 8 * index, table[index], 8);
    Store(file, 56, 2, 2);
    Store(file, 64 + 56, 1, 4);
    Store(file, 64 + 56 + 4, 6, 4);
    Store(file, 64 + 56 + 8, 0x2000, 8);
    Store(file, 64 + 56 + 16, Base + 0x2000, 8);
    Store(file, 64 + 56 + 24, Base + 0x2000, 8);
    Store(file, 64 + 56 + 32, table.size() * 8, 8);
    Store(file, 64 + 56 + 40, table.size() * 8, 8);
    Store(file, 64 + 56 + 48, 0x1000, 8);
    file.resize(0x31B0, 0);
    const std::uint64_t dynamic[4][2] = {{7, Base + 0x3100}, {8, relocationCount * 24}, {9, 24}, {0, 0}};
    for (std::size_t index = 0; index < 4; ++index) {
        Store(file, 0x3000 + 16 * index, dynamic[index][0], 8);
        Store(file, 0x3000 + 16 * index + 8, dynamic[index][1], 8);
    }
    for (std::size_t index = 0; index < relocationCount; ++index) {
        Store(file, 0x3100 + 24 * index, relocations[index][0], 8);
        Store(file, 0x3100 + 24 * index + 8, relocations[index][1], 8);
        Store(file, 0x3100 + 24 * index + 16, relocations[index][2], 8);
    }
    Store(file, 56, 4, 2);
    Store(file, 64 + 2 * 56, 1, 4);
    Store(file, 64 + 2 * 56 + 4, 4, 4);
    Store(file, 64 + 2 * 56 + 8, 0x3000, 8);
    Store(file, 64 + 2 * 56 + 16, Base + 0x3000, 8);
    Store(file, 64 + 2 * 56 + 24, Base + 0x3000, 8);
    Store(file, 64 + 2 * 56 + 32, 0x1B0, 8);
    Store(file, 64 + 2 * 56 + 40, 0x1B0, 8);
    Store(file, 64 + 2 * 56 + 48, 0x1000, 8);
    Store(file, 64 + 3 * 56, 2, 4);
    Store(file, 64 + 3 * 56 + 8, 0x3000, 8);
    Store(file, 64 + 3 * 56 + 16, Base + 0x3000, 8);
    Store(file, 64 + 3 * 56 + 24, Base + 0x3000, 8);
    Store(file, 64 + 3 * 56 + 32, 4 * 16, 8);
    return image;
}

Image MakeEntryImage(std::vector<std::uint64_t>& table) {
    std::vector<std::uint8_t> code;
    const auto address = [&code]() { return Code + code.size(); };
    code.push_back(0xE8);
    Append(code, 0, 4);
    const std::size_t zeroCall = code.size() - 5;
    code.push_back(0xE8);
    Append(code, 0, 4);
    const std::size_t callerCall = code.size() - 5;
    code.insert(code.end(), {0x48, 0x8D, 0x05});
    Append(code, 0, 4);
    const std::size_t takenLoad = code.size() - 7;
    code.push_back(0xE8);
    Append(code, 0, 4);
    const std::size_t gluedCall = code.size() - 5;
    code.push_back(0xC3);
    code.resize(0x20, 0xCC);
    Image image;
    image.merged = address();
    code.insert(code.end(), {0xB0, 0x01, 0x83, 0xFA, 0x02, 0x74, 0x10, 0x8B, 0x87, 0xE8, 0x02, 0x00, 0x00, 0x3B, 0x87, 0x14, 0x03, 0x00, 0x00, 0x75, 0x03});
    image.zero = address();
    code.insert(code.end(), {0x31, 0xC0, 0xC3});
    image.body = address();
    code.insert(code.end(), {0x55, 0x48, 0x89, 0xE5, 0xB8, 0x05, 0x00, 0x00, 0x00, 0x5D, 0xC3});
    code.resize(0x50, 0xCC);
    image.caller = address();
    code.insert(code.end(), {0x55, 0x48, 0x89, 0xE5, 0xB8, 0x01, 0x00, 0x00, 0x00, 0x5D, 0xC3});
    code.resize(0x60, 0xCC);
    image.swallowed = address();
    code.insert(code.end(), {0x55, 0x48, 0x89, 0xE5, 0xB8, 0x07, 0x00, 0x00, 0x00, 0x5D, 0xC3});
    code.resize(0x70, 0xCC);
    image.trap = address();
    code.insert(code.end(), {0x55, 0x48, 0x89, 0xE5, 0x0F, 0x0B});
    code.resize(0x80, 0xCC);
    image.taken = address();
    code.insert(code.end(), {0x48, 0x8B, 0x00, 0x48, 0x85, 0xC0, 0x74, 0x05, 0xB8, 0x09, 0x00, 0x00, 0x00, 0xC3, 0xB8, 0x08, 0x00, 0x00, 0x00, 0xC3});
    code.resize(0xA0, 0xCC);
    image.direct = address();
    code.insert(code.end(), {0xC3});
    code.resize(0xC0, 0xCC);
    const std::uint64_t tail = address();
    code.insert(code.end(), {0xC3});
    code.resize(0x100, 0xCC);
    image.paddedless = address();
    code.insert(code.end(), {0x55, 0x48, 0x89, 0xE5, 0x31, 0xC0, 0x5D, 0xC3});
    image.glued = address();
    code.insert(code.end(), {0x55, 0x48, 0x89, 0xE5, 0xB8, 0x0A, 0x00, 0x00, 0x00, 0x5D, 0xC3});
    code.resize(0x140, 0xCC);
    image.clustered = address();
    code.insert(code.end(), {0x55, 0x48, 0x89, 0xE5, 0x31, 0xC0, 0x5D, 0xC3});
    image.handlers = address();
    for (std::uint8_t value = 1; value <= 3; ++value) code.insert(code.end(), {0xB8, value, 0x00, 0x00, 0x00, 0xC3});
    code.resize(0x160, 0xCC);
    image.switching = address();
    code.insert(code.end(), {0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3});
    image.kase = address();
    code.insert(code.end(), {0xEB, 0xF8, 0xC3});
    code.resize(0x180, 0xCC);
    Store(code, zeroCall + 1, image.zero - (Code + zeroCall + 5), 4);
    Store(code, gluedCall + 1, image.paddedless - (Code + gluedCall + 5), 4);
    code[0xA0] = 0xE8;
    Store(code, 0xA1, image.clustered - (Code + 0xA5), 4);
    code[0xA5] = 0xE8;
    Store(code, 0xA6, image.switching - (Code + 0xAA), 4);
    code[0xAA] = 0xC3;
    Store(code, callerCall + 1, image.caller - (Code + callerCall + 5), 4);
    Store(code, takenLoad + 3, image.taken - (Code + takenLoad + 7), 4);
    table = {Code};

    auto& file = image.file;
    file.assign(0x1000, 0);
    const std::uint8_t ident[16] = {0x7F, 'E', 'L', 'F', 2, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    std::copy(ident, ident + 16, file.begin());
    Store(file, 16, 2, 2);
    Store(file, 18, 62, 2);
    Store(file, 20, 1, 4);
    Store(file, 24, Code, 8);
    Store(file, 32, 64, 8);
    Store(file, 52, 64, 2);
    Store(file, 54, 56, 2);
    Store(file, 58, 64, 2);
    Store(file, 60, 5, 2);
    Store(file, 62, 4, 2);
    Store(file, 64, 1, 4);
    Store(file, 68, 5, 4);
    Store(file, 80, Base, 8);
    Store(file, 88, Base, 8);
    Store(file, 96, 0x1000 + code.size(), 8);
    Store(file, 104, 0x1000 + code.size(), 8);
    Store(file, 112, 0x1000, 8);
    file.insert(file.end(), code.begin(), code.end());
    const std::uint64_t symbolTable = file.size();
    file.resize(file.size() + 4 * 24, 0);
    const std::uint64_t symbols[3][2] = {{Code, EntryBytes}, {image.direct, 0x20}, {tail, 0x40}};
    const std::uint64_t relocations[9][3] = {{Base + 0x2008, 8, image.merged}, {Base + 0x2010, 8, image.swallowed}, {Base + 0x2018, 8, image.trap}, {Base + 0x2020, 8, image.glued},
                                          {Base + 0x2028, 8, image.handlers}, {Base + 0x2030, 8, image.handlers + 6}, {Base + 0x2038, 8, image.handlers + 12}, {Base + 0x2040, 8, image.kase},
                                          {Base + 0x2048, 8, image.clustered}};
    const std::uint64_t symbolNames[3] = {1, 10, 20};
    for (std::size_t index = 0; index < 3; ++index) {
        Store(file, symbolTable + 24 * (index + 1), symbolNames[index], 4);
        Store(file, symbolTable + 24 * (index + 1) + 4, 0x12, 4);
        Store(file, symbolTable + 24 * (index + 1) + 6, 1, 2);
        Store(file, symbolTable + 24 * (index + 1) + 8, symbols[index][0], 8);
        Store(file, symbolTable + 24 * (index + 1) + 16, symbols[index][1], 8);
    }
    const std::uint64_t strings = file.size();
    const std::string names = std::string("\0rx_entry\0rx_direct\0rx_tail\0", sizeof("\0rx_entry\0rx_direct\0rx_tail\0") - 1);
    file.insert(file.end(), names.begin(), names.end());
    const std::uint64_t sectionNames = file.size();
    const std::string sections = std::string("\0.text\0.symtab\0.strtab\0.shstrtab\0", sizeof("\0.text\0.symtab\0.strtab\0.shstrtab\0") - 1);
    file.insert(file.end(), sections.begin(), sections.end());
    file.resize((file.size() + 7) & ~std::uint64_t{7}, 0);
    const std::uint64_t headers = file.size();
    file.resize(file.size() + 5 * 64, 0);
    Store(file, headers + 64 + 4, 1, 4);
    Store(file, headers + 64 + 8, 6, 8);
    Store(file, headers + 64 + 16, Code, 8);
    Store(file, headers + 64 + 24, 0x1000, 8);
    Store(file, headers + 64 + 32, code.size(), 8);
    Store(file, headers + 64 + 48, 16, 8);
    Store(file, headers + 128 + 4, 2, 4);
    Store(file, headers + 128 + 24, symbolTable, 8);
    Store(file, headers + 128 + 32, 4 * 24, 8);
    Store(file, headers + 128 + 40, 3, 4);
    Store(file, headers + 128 + 44, 1, 4);
    Store(file, headers + 128 + 56, 24, 8);
    Store(file, headers + 192 + 4, 3, 4);
    Store(file, headers + 192 + 24, strings, 8);
    Store(file, headers + 192 + 32, names.size(), 8);
    Store(file, headers + 256 + 4, 3, 4);
    Store(file, headers + 256 + 24, sectionNames, 8);
    Store(file, headers + 256 + 32, sections.size(), 8);
    Store(file, 40, headers, 8);
    file.resize(0x2000 + table.size() * 8 + 0x60, 0);
    for (std::size_t index = 0; index < table.size(); ++index) Store(file, 0x2000 + 8 * index, table[index], 8);
    Store(file, 56, 2, 2);
    Store(file, 64 + 56, 1, 4);
    Store(file, 64 + 56 + 4, 6, 4);
    Store(file, 64 + 56 + 8, 0x2000, 8);
    Store(file, 64 + 56 + 16, Base + 0x2000, 8);
    Store(file, 64 + 56 + 24, Base + 0x2000, 8);
    Store(file, 64 + 56 + 32, table.size() * 8 + 0x60, 8);
    Store(file, 64 + 56 + 40, table.size() * 8 + 0x60, 8);
    Store(file, 64 + 56 + 48, 0x1000, 8);
    file.resize(0x31E0, 0);
    const std::uint64_t dynamic[4][2] = {{7, Base + 0x3100}, {8, 9 * 24}, {9, 24}, {0, 0}};
    for (std::size_t index = 0; index < 4; ++index) {
        Store(file, 0x3000 + 16 * index, dynamic[index][0], 8);
        Store(file, 0x3000 + 16 * index + 8, dynamic[index][1], 8);
    }
    for (std::size_t index = 0; index < 9; ++index) {
        Store(file, 0x3100 + 24 * index, relocations[index][0], 8);
        Store(file, 0x3100 + 24 * index + 8, relocations[index][1], 8);
        Store(file, 0x3100 + 24 * index + 16, relocations[index][2], 8);
    }
    Store(file, 56, 4, 2);
    Store(file, 64 + 2 * 56, 1, 4);
    Store(file, 64 + 2 * 56 + 4, 4, 4);
    Store(file, 64 + 2 * 56 + 8, 0x3000, 8);
    Store(file, 64 + 2 * 56 + 16, Base + 0x3000, 8);
    Store(file, 64 + 2 * 56 + 24, Base + 0x3000, 8);
    Store(file, 64 + 2 * 56 + 32, 0x1E0, 8);
    Store(file, 64 + 2 * 56 + 40, 0x1E0, 8);
    Store(file, 64 + 2 * 56 + 48, 0x1000, 8);
    Store(file, 64 + 3 * 56, 2, 4);
    Store(file, 64 + 3 * 56 + 8, 0x3000, 8);
    Store(file, 64 + 3 * 56 + 16, Base + 0x3000, 8);
    Store(file, 64 + 3 * 56 + 24, Base + 0x3000, 8);
    Store(file, 64 + 3 * 56 + 32, 4 * 16, 8);
    return image;
}

struct TemporaryFile {
    explicit TemporaryFile(const Image& image) : path(std::filesystem::temp_directory_path() / "rx_function_discovery_test.elf") {
        std::ofstream stream(path, std::ios::binary | std::ios::trunc);
        stream.write(reinterpret_cast<const char*>(image.file.data()), static_cast<std::streamsize>(image.file.size()));
        Check(static_cast<bool>(stream), "cannot write the test image");
    }
    ~TemporaryFile() {
        std::error_code error;
        std::filesystem::remove(path, error);
    }
    std::filesystem::path path;
};

rx::ElfImage Load(const Image& image) {
    TemporaryFile file(image);
    return rx::ElfImage::Load(file.path);
}

const rx::ImageSymbol* FunctionAt(const std::vector<rx::ImageSymbol>& functions, std::uint64_t address) {
    const auto found = std::find_if(functions.begin(), functions.end(), [address](const rx::ImageSymbol& symbol) { return symbol.address == address; });
    return found == functions.end() ? nullptr : &*found;
}

void CheckSplit(bool indirect, std::uint64_t blobBytes, std::size_t expectedFunctions) {
    const auto image = MakeImage(indirect, blobBytes);
    const auto loaded = Load(image);
    const auto functions = rx::DiscoverFunctions(loaded, loaded.Functions());
    Check(functions.size() == expectedFunctions, "unexpected function count " + std::to_string(functions.size()));
    for (std::size_t index = 0; index < functions.size(); ++index) {
        Check(functions[index].size != 0, "empty function");
        if (index != 0) Check(functions[index - 1].address + functions[index - 1].size <= functions[index].address, "functions overlap or are unsorted");
    }
    for (const auto& symbol : functions) {
        Check(symbol.size <= OversizedFunctionBytes, "function larger than the oversized limit");
        Check(symbol.address > image.blob || image.blob >= symbol.address + symbol.size, "the data blob was merged into a function");
    }
    const auto* entry = FunctionAt(functions, Code);
    Check(entry != nullptr && entry->name == "rx_entry" && entry->size == EntryBytes, "the entry function changed");
    const auto* worker = FunctionAt(functions, image.worker);
    Check(worker != nullptr, "the worker function is missing");
    Check(worker->size == (indirect ? 20u : 9u), "unexpected worker size " + std::to_string(worker->size));
    const auto* helper = FunctionAt(functions, image.helper);
    Check(helper != nullptr && helper->size == 5, "the helper function is missing or has the wrong size");
    if (blobBytes > OversizedFunctionBytes) {
        const auto translation = rx::TranslateSplit(loaded, functions, 4, {});
        std::size_t total = 0;
        for (const auto& file : translation.files) total += file.source.size();
        Check(translation.report.functions == functions.size(), "the translation skipped functions");
        Check(translation.report.instructions < 64, "the data blob was translated as code");
        Check(total < 64 * 1024, "the translated output is not split into small parts");
    }
}

void CheckForcedCut() {
    const auto image = MakeForcedCutImage();
    const auto loaded = Load(image);
    const auto functions = rx::DiscoverFunctions(loaded, loaded.Functions());
    Check(functions.size() == 4, "unexpected function count " + std::to_string(functions.size()));
    std::uint64_t covered = 0;
    for (const auto& symbol : functions) {
        Check(symbol.size <= (1ull << 16), "a piece exceeds 64 KiB: " + std::to_string(symbol.size));
        Check(symbol.address > image.blob || image.blob >= symbol.address + symbol.size, "the data blob was merged into a function");
        covered += symbol.size;
    }
    Check(FunctionAt(functions, image.worker) != nullptr, "the loop function is missing");
    Check(FunctionAt(functions, image.helper) != nullptr, "the helper function is missing");
    Check(covered == EntryBytes + 70 * 1024 + 5 + 4, "unexpected coverage " + std::to_string(covered));
    Check(FunctionAt(functions, image.worker)->size == (1ull << 16), "the loop function was not cut at 64 KiB: " + std::to_string(FunctionAt(functions, image.worker)->size) + " " + std::to_string(functions[1].address - image.worker) + "+" + std::to_string(functions[1].size) + " " + std::to_string(functions[2].address - image.worker) + "+" + std::to_string(functions[2].size));
}

void CheckUnchanged() {
    const auto image = MakeImage(false, 16);
    const auto loaded = Load(image);
    const auto functions = rx::DiscoverFunctions(loaded, loaded.Functions());
    Check(functions.size() == 2, "the small image lost functions");
    const auto* worker = FunctionAt(functions, image.worker);
    const auto* helper = FunctionAt(functions, image.helper);
    Check(worker != nullptr && worker->name == "sub_401020" && worker->size == image.end - image.worker, "the small image changed the worker function");
    Check(helper == nullptr, "the small image changed the coverage of the worker function");
}

void CheckSeeds() {
    std::vector<std::uint64_t> table;
    const auto image = MakeSeedImage(table);
    const auto loaded = Load(image);
    unsetenv("RX_SEED_POINTERS");
    unsetenv("RX_SEED_PROLOGUES");
    const auto plain = rx::DiscoverFunctions(loaded, loaded.Functions());
    Check(plain.size() == 3, "the seed image changed without switches: " + std::to_string(plain.size()));
    Check(FunctionAt(plain, image.worker) == nullptr && FunctionAt(plain, image.helper) == nullptr, "an indirect function was found without switches");
    setenv("RX_SEED_POINTERS", "1", 1);
    const auto pointers = rx::DiscoverFunctions(loaded, loaded.Functions());
    Check(pointers.size() == 5, "unexpected count with pointer seeds: " + std::to_string(pointers.size()));
    const auto* pointer = FunctionAt(pointers, image.worker);
    Check(pointer != nullptr && pointer->size == 6, "the pointer-only function is missing or keeps its padding: " + std::to_string(pointer == nullptr ? 0 : pointer->size));
    const auto* relocated = FunctionAt(pointers, Code + 0xA0);
    Check(relocated != nullptr && relocated->size == 6, "the relocation-only function is missing or keeps its padding: " + std::to_string(relocated == nullptr ? 0 : relocated->size));
    Check(FunctionAt(pointers, image.helper) == nullptr, "the prologue-only function was found by pointers");
    unsetenv("RX_SEED_POINTERS");
    setenv("RX_SEED_PROLOGUES", "1", 1);
    const auto prologues = rx::DiscoverFunctions(loaded, loaded.Functions());
    Check(prologues.size() == 4, "unexpected count with prologue seeds: " + std::to_string(prologues.size()));
    const auto* prologue = FunctionAt(prologues, image.helper);
    Check(prologue != nullptr && prologue->size == 0x0B, "the prologue-only function is missing or keeps its padding: " + std::to_string(prologue == nullptr ? 0 : prologue->size));
    Check(FunctionAt(prologues, image.worker) == nullptr, "the pointer-only function was found by prologues");
    setenv("RX_SEED_POINTERS", "1", 1);
    const auto both = rx::DiscoverFunctions(loaded, loaded.Functions());
    Check(both.size() == 6, "unexpected count with both seeds: " + std::to_string(both.size()));
    Check(FunctionAt(both, image.worker) != nullptr && FunctionAt(both, image.worker)->size == 6, "the pointer function is missing or has the wrong size");
    Check(FunctionAt(both, image.helper) != nullptr && FunctionAt(both, image.helper)->size == 0x0B, "the prologue function is missing or has the wrong size");
    Check(FunctionAt(both, Code + 0xA0) != nullptr, "the relocation function is missing");
    Check(FunctionAt(both, image.blob) == nullptr, "an undecodable data pointer became a function");
    Check(FunctionAt(both, image.end) == nullptr, "a data pointer without a return became a function");
    unsetenv("RX_SEED_POINTERS");
    unsetenv("RX_SEED_PROLOGUES");
}

void CheckSeedBounds() {
    std::vector<std::uint64_t> table;
    const auto image = MakeSeedImage(table, true);
    const auto loaded = Load(image);
    unsetenv("RX_SEED_POINTERS");
    unsetenv("RX_SEED_PROLOGUES");
    const auto plain = rx::DiscoverFunctions(loaded, loaded.Functions());
    Check(plain.size() == 3, "the extended seed image changed without switches: " + std::to_string(plain.size()));
    Check(FunctionAt(plain, image.island) == nullptr && FunctionAt(plain, image.stray) == nullptr && FunctionAt(plain, image.tablejump) == nullptr, "a seeded function was found without switches");
    const auto plainTranslation = rx::TranslateSplit(loaded, plain, 1, {});
    setenv("RX_SEED_POINTERS", "1", 1);
    setenv("RX_SEED_PROLOGUES", "1", 1);
    const auto functions = rx::DiscoverFunctions(loaded, loaded.Functions());
    Check(functions.size() == 10, "unexpected count with bounded seeds: " + std::to_string(functions.size()));
    const auto* thunk = FunctionAt(functions, image.thunk);
    Check(thunk != nullptr && thunk->size == 0x0B, "the function whose only transfer calls the procedure linkage table is missing or has the wrong size: " + std::to_string(thunk == nullptr ? 0 : thunk->size));
    const auto* island = FunctionAt(functions, image.island);
    Check(island != nullptr && island->size == 0x17, "the island lost its cold block or kept its trailing padding: " + std::to_string(island == nullptr ? 0 : island->size));
    const auto* stray = FunctionAt(functions, image.stray);
    Check(stray != nullptr && stray->size == 6, "the stray function kept what follows it: " + std::to_string(stray == nullptr ? 0 : stray->size));
    Check(FunctionAt(functions, image.ghost) == nullptr, "an unreferenced function became a seed");
    const auto* tablejump = FunctionAt(functions, image.tablejump);
    Check(tablejump != nullptr && tablejump->size == 0x19, "the code after the indirect jump was dropped or its padding kept: " + std::to_string(tablejump == nullptr ? 0 : tablejump->size));
    const auto translation = rx::TranslateSplit(loaded, functions, 1, {});
    Check(translation.report.traps == plainTranslation.report.traps + 5, "the seeds added traps beyond the padding inside the island and the ud2 of the thunk: " + std::to_string(translation.report.traps) + " vs " + std::to_string(plainTranslation.report.traps));
    Check(translation.report.functions == functions.size() && translation.report.instructions > plainTranslation.report.instructions, "the bounded functions were not all translated");
    unsetenv("RX_SEED_POINTERS");
    unsetenv("RX_SEED_PROLOGUES");
}


void CheckSeedEntries() {
    std::vector<std::uint64_t> table;
    const auto image = MakeEntryImage(table);
    const auto loaded = Load(image);
    unsetenv("RX_SEED_POINTERS");
    unsetenv("RX_SEED_PROLOGUES");
    unsetenv("RX_SEED_ENTRIES");
    const auto plain = rx::DiscoverFunctions(loaded, loaded.Functions());
    Check(plain.size() == 8, "the entry image changed without switches: " + std::to_string(plain.size()));
    Check(FunctionAt(plain, image.clustered) != nullptr && FunctionAt(plain, image.switching) != nullptr && FunctionAt(plain, image.handlers) == nullptr && FunctionAt(plain, image.kase) == nullptr, "only the call targets behind the last call target are entries without switches");
    Check(FunctionAt(plain, image.paddedless) != nullptr && FunctionAt(plain, image.paddedless)->size == image.clustered - image.paddedless, "the call target does not swallow the glued entry: " + std::to_string(FunctionAt(plain, image.paddedless) == nullptr ? 0 : FunctionAt(plain, image.paddedless)->size));
    Check(FunctionAt(plain, image.glued) == nullptr, "the glued entry was found without switches");
    Check(FunctionAt(plain, image.zero) != nullptr && FunctionAt(plain, image.zero)->size == image.caller - image.zero, "the call target does not reach the next known function: " + std::to_string(FunctionAt(plain, image.zero) == nullptr ? 0 : FunctionAt(plain, image.zero)->size));
    Check(FunctionAt(plain, image.caller) != nullptr && FunctionAt(plain, image.swallowed) == nullptr, "a swallowed entry was found without switches");
    setenv("RX_SEED_POINTERS", "1", 1);
    setenv("RX_SEED_PROLOGUES", "1", 1);
    const auto seeds = rx::DiscoverFunctions(loaded, loaded.Functions());
    Check(FunctionAt(seeds, image.merged) == nullptr && FunctionAt(seeds, image.trap) == nullptr && FunctionAt(seeds, image.taken) == nullptr && FunctionAt(seeds, image.glued) == nullptr && FunctionAt(seeds, image.handlers) == nullptr, "the merged entry, the trap stub, the taken address, the glued entry or a handler passed without the entry switch");
    setenv("RX_SEED_ENTRIES", "1", 1);
    const auto functions = rx::DiscoverFunctions(loaded, loaded.Functions());
    Check(functions.size() == 18, "unexpected count with entry seeds: " + std::to_string(functions.size()));
    for (std::size_t index = 0; index < functions.size(); ++index) {
        Check(functions[index].size != 0, "an entry seed produced an empty function");
        if (index != 0) Check(functions[index - 1].address + functions[index - 1].size <= functions[index].address, "the entry seeds overlap or are unsorted");
    }
    const auto sized = [&](std::uint64_t address, std::uint64_t size, const char* what) {
        const auto* found = FunctionAt(functions, address);
        Check(found != nullptr && found->size == size, std::string(what) + " is missing or has the wrong size: " + std::to_string(found == nullptr ? 0 : found->size));
    };
    sized(image.merged, 0x15, "the merged entry");
    sized(image.zero, 2, "the cut call target");
    sized(image.zero + 2, 1, "the shared return");
    sized(image.body, 0x0B, "the body after the shared return");
    sized(image.caller, 0x0B, "the call target that follows the swallowed function");
    sized(image.swallowed, 0x0B, "the swallowed function");
    sized(image.trap, 6, "the trap stub");
    sized(image.taken, 0x14, "the address taken in code");
    sized(image.paddedless, 8, "the call target that swallowed the glued entry");
    sized(image.glued, 0x0B, "the glued entry");
    sized(image.clustered, 8, "the call target in front of the handlers");
    sized(image.handlers, 6, "the first handler");
    sized(image.handlers + 6, 6, "the second handler");
    sized(image.handlers + 12, 6, "the third handler");
    sized(image.switching, 9, "the call target whose case jumps back into it");
    Check(FunctionAt(functions, image.kase) == nullptr, "a case label that jumps back into its function was cut out as a function");
    const auto translation = rx::TranslateSplit(loaded, functions, 1, {});
    Check(translation.report.functions == functions.size(), "the entry seeds were not all translated");
    Check(translation.report.traps >= 1, "the trap stub lost its trap");
    unsetenv("RX_SEED_POINTERS");
    unsetenv("RX_SEED_PROLOGUES");
    unsetenv("RX_SEED_ENTRIES");
}

}

int main() {
    try {
        CheckSplit(false, OversizedFunctionBytes + 0x1000, 3);
        CheckSplit(true, OversizedFunctionBytes + 0x1000, 3);
        CheckUnchanged();
        CheckForcedCut();
        CheckSeeds();
        CheckSeedBounds();
        CheckSeedEntries();
        std::printf("rx_function_discovery_test: ok\n");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "rx_function_discovery_test: %s\n", error.what());
        return 1;
    }
}
