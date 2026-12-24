#include "ElfImage.hpp"
#include "Translator.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace {

constexpr std::uint64_t Base = 0x400000;
constexpr std::uint64_t TextBytes = 0x101000;
constexpr std::uint64_t RodataBytes = 0x2000;
constexpr std::uint64_t DataBytes = 0x3000;
constexpr std::uint64_t Rodata = 0x600000;
constexpr std::uint64_t Data = 0x700000;
constexpr std::uint64_t Dynamic = Data + 0x1000;
constexpr std::uint64_t Relocations = Data + 0x2000;
constexpr std::uint64_t Entry = 0x401000;

constexpr std::uint64_t Prologue = 0x47FF80;
constexpr std::uint64_t PrologueReturn = 0x480040;
constexpr std::uint64_t AfterPrologue = 0x480080;
constexpr std::uint64_t Function = 0x4FFF80;
constexpr std::uint64_t FunctionReturn = 0x500040;
constexpr std::uint64_t AfterFunction = 0x500080;
constexpr std::uint64_t RelocatedOnly = 0x500200;
constexpr std::uint64_t RawOnly = 0x500280;
constexpr std::uint64_t LeafBytes = 6;

constexpr std::uint64_t Numbers[] = {0x500000, 0x500001, 0x500008, 0x480000, 0x480001, 0x480008};

struct Failure : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct Failures {
    void Add(const std::string& what) { messages.push_back(what); }
    void Raise(const std::string& what) const {
        if (messages.empty()) return;
        std::string text = what + ": " + std::to_string(messages.size()) + " checks failed";
        for (const auto& message : messages) text += "\n  " + message;
        throw Failure(text);
    }
    std::vector<std::string> messages;
};

void Store(std::vector<std::uint8_t>& out, std::size_t offset, std::uint64_t value, unsigned bytes) {
    for (unsigned index = 0; index < bytes; ++index) out[offset + index] = static_cast<std::uint8_t>(value >> (8 * index));
}

std::string Hex(std::uint64_t value) {
    char text[32];
    std::snprintf(text, sizeof(text), "%#llx", static_cast<unsigned long long>(value));
    return text;
}

enum class Pointers {
    Relative,
    None,
    Symbolic,
};

std::vector<std::uint8_t> MakeImage(Pointers pointers) {
    const std::uint64_t rodataOffset = TextBytes;
    const std::uint64_t dataOffset = TextBytes + RodataBytes;
    const std::uint64_t sections = dataOffset + DataBytes;
    std::vector<std::uint8_t> file(sections + 8 * 64 + 0x400, 0);
    const auto code = [&](std::uint64_t address, std::initializer_list<std::uint8_t> bytes) {
        std::copy(bytes.begin(), bytes.end(), file.begin() + static_cast<std::ptrdiff_t>(address - Base));
    };
    const auto fill = [&](std::uint64_t begin, std::uint64_t end, std::uint8_t byte) {
        std::fill(file.begin() + static_cast<std::ptrdiff_t>(begin - Base), file.begin() + static_cast<std::ptrdiff_t>(end - Base), byte);
    };

    code(Entry, {0xC3});
    fill(Entry + 1, Entry + 0x20, 0xCC);
    code(Prologue, {0x55, 0x48, 0x89, 0xE5});
    fill(Prologue + 4, PrologueReturn - 2, 0x90);
    code(PrologueReturn - 2, {0x5D, 0xC3});
    fill(PrologueReturn, AfterPrologue + 0x40, 0xCC);
    code(AfterPrologue, {0xC3});
    code(Function, {0x55, 0x48, 0x89, 0xE5});
    fill(Function + 4, 0x4FFFFE, 0x90);
    code(0x4FFFFE, {0x48, 0x83, 0xC0, 0x01});
    fill(0x500002, FunctionReturn - 2, 0x90);
    code(FunctionReturn - 2, {0x5D, 0xC3});
    fill(FunctionReturn, AfterFunction + 0x40, 0xCC);
    code(AfterFunction, {0xC3});
    code(RelocatedOnly, {0xB8, 0x02, 0x00, 0x00, 0x00, 0xC3});
    fill(RelocatedOnly + LeafBytes, RelocatedOnly + 0x40, 0xCC);
    code(RawOnly, {0xB8, 0x03, 0x00, 0x00, 0x00, 0xC3});
    fill(RawOnly + LeafBytes, RawOnly + 0x40, 0xCC);

    for (std::size_t index = 0; index < std::size(Numbers); ++index) {
        Store(file, rodataOffset + 16 * index, index + 1, 8);
        Store(file, rodataOffset + 16 * index + 8, Numbers[index], 8);
    }

    const bool relative = pointers == Pointers::Relative;
    const std::uint64_t slotRelocations[2][3] = {{Data, 8, RelocatedOnly}, {Data + 0x10, 8, Function}};
    if (!relative) {
        Store(file, dataOffset, RelocatedOnly, 8);
        Store(file, dataOffset + 0x10, Function, 8);
    }
    Store(file, dataOffset + 8, RawOnly, 8);
    std::size_t relocationCount = 0;
    if (relative) {
        for (const auto& entry : slotRelocations) {
            Store(file, dataOffset + 0x2000 + 24 * relocationCount, entry[0], 8);
            Store(file, dataOffset + 0x2000 + 24 * relocationCount + 8, entry[1], 8);
            Store(file, dataOffset + 0x2000 + 24 * relocationCount + 16, entry[2], 8);
            ++relocationCount;
        }
    } else if (pointers == Pointers::Symbolic) {
        Store(file, dataOffset + 0x2000 + 8, (1ull << 32) | 1, 8);
        relocationCount = 1;
    }
    const std::uint64_t dynamic[4][2] = {{7, Relocations}, {8, relocationCount * 24}, {9, 24}, {0, 0}};
    if (pointers != Pointers::None) {
        for (std::size_t index = 0; index < 4; ++index) {
            Store(file, dataOffset + 0x1000 + 16 * index, dynamic[index][0], 8);
            Store(file, dataOffset + 0x1000 + 16 * index + 8, dynamic[index][1], 8);
        }
    }

    const std::uint8_t ident[16] = {0x7F, 'E', 'L', 'F', 2, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    std::copy(ident, ident + 16, file.begin());
    Store(file, 16, pointers == Pointers::Symbolic ? 3 : 2, 2);
    Store(file, 18, 62, 2);
    Store(file, 20, 1, 4);
    Store(file, 24, Entry, 8);
    Store(file, 32, 64, 8);
    Store(file, 40, sections, 8);
    Store(file, 52, 64, 2);
    Store(file, 54, 56, 2);
    Store(file, 56, pointers == Pointers::None ? 3 : 4, 2);
    Store(file, 58, 64, 2);
    Store(file, 60, 5, 2);
    Store(file, 62, 4, 2);
    const auto header = [&](std::size_t index, std::uint32_t type, std::uint32_t flags, std::uint64_t offset, std::uint64_t address, std::uint64_t size) {
        Store(file, 64 + 56 * index, type, 4);
        Store(file, 64 + 56 * index + 4, flags, 4);
        Store(file, 64 + 56 * index + 8, offset, 8);
        Store(file, 64 + 56 * index + 16, address, 8);
        Store(file, 64 + 56 * index + 24, address, 8);
        Store(file, 64 + 56 * index + 32, size, 8);
        Store(file, 64 + 56 * index + 40, size, 8);
        Store(file, 64 + 56 * index + 48, 0x1000, 8);
    };
    header(0, 1, 5, 0, Base, TextBytes);
    header(1, 1, 4, rodataOffset, Rodata, RodataBytes);
    header(2, 1, 6, dataOffset, Data, DataBytes);
    if (pointers != Pointers::None) header(3, 2, 6, dataOffset + 0x1000, Dynamic, 0x100);

    const std::uint64_t symbolTable = sections + 5 * 64;
    const std::string names = std::string("\0rx_entry\0rx_after_prologue\0rx_after_function\0", sizeof("\0rx_entry\0rx_after_prologue\0rx_after_function\0") - 1);
    const std::uint64_t strings = symbolTable + 4 * 24;
    const std::string sectionNames = std::string("\0.text\0.symtab\0.strtab\0.shstrtab\0", sizeof("\0.text\0.symtab\0.strtab\0.shstrtab\0") - 1);
    const std::uint64_t sectionStrings = strings + names.size();
    std::copy(names.begin(), names.end(), file.begin() + static_cast<std::ptrdiff_t>(strings));
    std::copy(sectionNames.begin(), sectionNames.end(), file.begin() + static_cast<std::ptrdiff_t>(sectionStrings));
    const std::uint64_t symbols[3][3] = {{1, Entry, 0x20}, {10, AfterPrologue, 0x40}, {28, AfterFunction, 0x40}};
    for (std::size_t index = 0; index < 3; ++index) {
        Store(file, symbolTable + 24 * (index + 1), symbols[index][0], 4);
        file[symbolTable + 24 * (index + 1) + 4] = 0x12;
        Store(file, symbolTable + 24 * (index + 1) + 6, 1, 2);
        Store(file, symbolTable + 24 * (index + 1) + 8, symbols[index][1], 8);
        Store(file, symbolTable + 24 * (index + 1) + 16, symbols[index][2], 8);
    }
    const auto section = [&](std::size_t index, std::uint32_t name, std::uint32_t type, std::uint64_t address, std::uint64_t offset, std::uint64_t size, std::uint32_t link, std::uint64_t entrySize) {
        Store(file, sections + 64 * index, name, 4);
        Store(file, sections + 64 * index + 4, type, 4);
        Store(file, sections + 64 * index + 16, address, 8);
        Store(file, sections + 64 * index + 24, offset, 8);
        Store(file, sections + 64 * index + 32, size, 8);
        Store(file, sections + 64 * index + 40, link, 4);
        Store(file, sections + 64 * index + 56, entrySize, 8);
    };
    section(1, 1, 1, Base, 0, TextBytes, 0, 0);
    section(2, 7, 2, 0, symbolTable, 4 * 24, 3, 24);
    section(3, 15, 3, 0, strings, names.size(), 0, 0);
    section(4, 23, 3, 0, sectionStrings, sectionNames.size(), 0, 0);
    return file;
}

struct TemporaryFile {
    explicit TemporaryFile(const std::vector<std::uint8_t>& file) : path(std::filesystem::temp_directory_path() / "rx_raw_pointer_seeds_test.elf") {
        std::ofstream stream(path, std::ios::binary | std::ios::trunc);
        stream.write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
        if (!stream) throw Failure("cannot write the test image");
    }
    ~TemporaryFile() {
        std::error_code error;
        std::filesystem::remove(path, error);
    }
    std::filesystem::path path;
};

rx::ElfImage Load(const std::vector<std::uint8_t>& file) {
    TemporaryFile temporary(file);
    return rx::ElfImage::Load(temporary.path);
}

const rx::ImageSymbol* FunctionAt(const std::vector<rx::ImageSymbol>& functions, std::uint64_t address) {
    const auto found = std::find_if(functions.begin(), functions.end(), [address](const rx::ImageSymbol& symbol) { return symbol.address == address; });
    return found == functions.end() ? nullptr : &*found;
}

void SetSwitch(const char* name, bool on) {
    if (on) setenv(name, "1", 1);
    else unsetenv(name);
}

void SetSwitches(bool production) {
    SetSwitch("RX_SEED_POINTERS", true);
    SetSwitch("RX_SEED_PROLOGUES", production);
    SetSwitch("RX_SEED_ENTRIES", production);
}

void ClearSwitches() {
    SetSwitch("RX_SEED_POINTERS", false);
    SetSwitch("RX_SEED_PROLOGUES", false);
    SetSwitch("RX_SEED_ENTRIES", false);
}

std::vector<std::uint64_t> ConstantDispatchTargets(const std::string& source) {
    std::vector<std::uint64_t> targets;
    constexpr std::string_view open = "rx::Dispatch(ctx, ";
    constexpr std::string_view immediate = ", rx_module_base + 0x";
    for (std::size_t at = source.find(open); at != std::string::npos; at = source.find(open, at + open.size())) {
        const auto end = source.find(");", at);
        if (end == std::string::npos) break;
        const std::string_view call(source.data() + at + open.size(), end - (at + open.size()));
        const auto last = call.rfind(immediate);
        if (last == std::string_view::npos) continue;
        const std::string_view number = call.substr(last + immediate.size());
        const auto digits = number.find_first_not_of("0123456789abcdef");
        if (digits == 0 || digits == std::string_view::npos || number.substr(digits) != "ull") continue;
        targets.push_back(std::stoull(std::string(number.substr(0, digits)), nullptr, 16));
    }
    return targets;
}

void CheckWellFormed(const rx::ElfImage& image, const std::vector<rx::ImageSymbol>& functions, Failures& failures) {
    if (functions.empty()) {
        failures.Add("no function was found");
        return;
    }
    std::set<std::uint64_t> starts;
    for (const auto& function : functions) starts.insert(function.address);
    for (std::size_t index = 0; index < functions.size(); ++index) {
        const auto& function = functions[index];
        if (function.size == 0) failures.Add("empty function at " + Hex(function.address));
        if (index != 0 && functions[index - 1].address + functions[index - 1].size > function.address) failures.Add("functions overlap or are unsorted at " + Hex(function.address));
    }
    const auto translation = rx::Translate(image, functions, {});
    if (translation.report.functions != functions.size()) {
        failures.Add("the translation skipped functions: " + std::to_string(translation.report.functions) + " of " + std::to_string(functions.size()));
    }
    for (const auto target : ConstantDispatchTargets(translation.source)) {
        if (!starts.contains(target)) failures.Add("the generated code dispatches to " + Hex(target) + ", which is not a function entry");
    }
}

void CheckSeededLeaf(const std::vector<rx::ImageSymbol>& functions, std::uint64_t address, Failures& failures) {
    const auto* leaf = FunctionAt(functions, address);
    if (leaf == nullptr) failures.Add("the function reached through a pointer slot is missing at " + Hex(address));
    else if (leaf->size != LeafBytes) failures.Add("unexpected size of the function at " + Hex(address) + ": " + std::to_string(leaf->size));
}

void CheckWhole(const std::vector<rx::ImageSymbol>& functions, std::uint64_t address, std::uint64_t returnEnd, std::uint64_t limit, Failures& failures) {
    const auto* function = FunctionAt(functions, address);
    if (function == nullptr) failures.Add("the function is missing at " + Hex(address));
    else if (function->size != returnEnd - address) {
        failures.Add("the function at " + Hex(address) + " was cut to " + std::to_string(function->size) + " of " + std::to_string(returnEnd - address) + " bytes");
    }
    for (const auto& other : functions) {
        if (other.address > address && other.address < limit) failures.Add("a seed landed inside the function at " + Hex(address) + ": " + Hex(other.address));
    }
}

void CheckRelativeImage() {
    const std::string what = "the image with R_X86_64_RELATIVE relocations";
    auto image = Load(MakeImage(Pointers::Relative));
    if (image.Relocations().second != 2 * 24) throw Failure(what + ": the relocation table is not where the translator reads it");
    for (const bool production : {false, true}) {
        SetSwitches(production);
        Failures failures;
        const auto functions = rx::DiscoverFunctions(image, image.Functions());
        CheckWhole(functions, Function, FunctionReturn, AfterFunction, failures);
        if (production) CheckWhole(functions, Prologue, PrologueReturn, AfterPrologue, failures);
        CheckSeededLeaf(functions, RelocatedOnly, failures);
        CheckWellFormed(image, functions, failures);
        failures.Raise(what + (production ? " (production switches)" : " (pointer switch)"));
    }
}

void CheckUnrelocatedImage(Pointers pointers, const std::string& what) {
    auto image = Load(MakeImage(pointers));
    for (const bool production : {false, true}) {
        SetSwitches(production);
        Failures failures;
        const auto functions = rx::DiscoverFunctions(image, image.Functions());
        CheckSeededLeaf(functions, RelocatedOnly, failures);
        CheckSeededLeaf(functions, RawOnly, failures);
        failures.Raise("an image " + what + (production ? " (production switches)" : " (pointer switch)"));
    }
}

}

int main() {
    try {
        CheckRelativeImage();
        CheckUnrelocatedImage(Pointers::None, "without a dynamic table");
        CheckUnrelocatedImage(Pointers::Symbolic, "whose relocation table has no R_X86_64_RELATIVE entry");
        ClearSwitches();
        std::printf("rx_raw_pointer_seeds_test: ok\n");
        return 0;
    } catch (const std::exception& error) {
        ClearSwitches();
        std::fprintf(stderr, "rx_raw_pointer_seeds_test: %s\n", error.what());
        return 1;
    }
}
