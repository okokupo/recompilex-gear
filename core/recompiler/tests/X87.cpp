#include "ElfImage.hpp"
#include "Translator.hpp"
#include "rx/Runtime.hpp"

#include <algorithm>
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
constexpr std::uint64_t EntryBytes = 0x40;
constexpr std::uint64_t HelperBytes = 0x80;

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
    const std::uint64_t symbols[2][2] = {{Code, EntryBytes}, {Code + 0x40, HelperBytes}};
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
        path = std::filesystem::temp_directory_path() / ("rx_x87_" + std::to_string(::getpid()) + ".elf");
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
    0xd9, 0xe8,
    0xd9, 0xee,
    0xd9, 0x00,
    0xdd, 0x00,
    0xdb, 0x28,
    0xd9, 0xc2,
    0xd9, 0x10,
    0xdd, 0x10,
    0xdd, 0xd1,
    0xdd, 0xd8,
    0xdd, 0xd9,
    0xdd, 0x18,
    0xdb, 0x38,
    0xd9, 0xc9,
    0xd9, 0xca,
    0xd9, 0xe0,
    0xd9, 0xe1,
    0xdb, 0xe3,
    0xdb, 0xe2,
    0xc3,
};
const std::uint8_t Helper[] = {
    0xdf, 0x28,
    0xdb, 0x00,
    0xdb, 0x08,
    0xdf, 0x38,
    0xdb, 0x10,
    0xda, 0xc2,
    0xda, 0xca,
    0xdb, 0xd1,
    0xdb, 0xc0,
    0xdb, 0xc9,
    0xdb, 0xe9,
    0xdf, 0xea,
    0xd8, 0xd1,
    0xdd, 0xe1,
    0xd8, 0xd9,
    0xdc, 0x00,
    0xd8, 0xc1,
    0xdc, 0xc1,
    0xde, 0xc1,
    0xd8, 0x08,
    0xd8, 0xc8,
    0xdc, 0xca,
    0xde, 0xc9,
    0xda, 0x20,
    0xde, 0x20,
    0xd8, 0xe1,
    0xd8, 0xe9,
    0xdc, 0xe9,
    0xdc, 0xe1,
    0xde, 0xe9,
    0xde, 0xe1,
    0xde, 0xf9,
    0xde, 0xf1,
    0xdc, 0x30,
    0xd8, 0x38,
    0xd8, 0xf9,
    0xda, 0x30,
    0xc3,
};

void Forms() {
    std::vector<std::uint8_t> code(Entry, Entry + sizeof(Entry));
    code.resize(0x40, 0xcc);
    code.insert(code.end(), Helper, Helper + sizeof(Helper));
    code.resize(0xc0, 0xcc);
    const auto image = Load(MakeImage(code));
    const auto functions = rx::DiscoverFunctions(image, image.Functions());
    Check(functions.size() == 2, "the two x87 functions were not both discovered: " + std::to_string(functions.size()));
    const auto translation = rx::Translate(image, functions);
    const std::string& source = translation.source;
    if (const char* dump = std::getenv("RX_X87_DUMP")) {
        std::ofstream stream(dump, std::ios::binary | std::ios::trunc);
        stream << source;
    }
    Check(translation.report.unsupportedInstructions == 0, "an x87 instruction still emits a stop stub: " + UnsupportedList(translation.report));
    Check(Count(source, "rx::Unimplemented(") == 0, "a stop stub remains in the translated functions");
    Check(Count(source, "#include \"rx/X87.hpp\"") == 1, "the translated source includes the x87 model");
    const auto split = rx::TranslateSplit(image, functions, 2);
    std::string module;
    std::string parts;
    for (const auto& file : split.files) {
        if (file.name == "Module.hpp") module = file.source;
        if (file.name != "Module.hpp" && file.name != "Module.cpp") parts += file.source;
        if (const char* dump = std::getenv("RX_X87_SPLIT_DUMP")) {
            std::filesystem::create_directories(dump);
            std::ofstream stream(std::filesystem::path(dump) / file.name, std::ios::binary | std::ios::trunc);
            stream << file.source;
        }
    }
    Check(Count(parts, "rx::X87Push(ctx, {0x3FFF, 0x8000000000000000ull});") == 1, "the split parts call the x87 model like the single source");
    for (std::size_t at = source.find("#include \"rx/"); at != std::string::npos; at = source.find("#include \"rx/", at + 1)) {
        const auto line = source.substr(at, source.find('\n', at) - at);
        Check(Count(module, line) == 1, "the module header of the split translation lacks " + line + " (the split parts need it)");
    }
    Check(Count(source, "rx::X87Push(ctx, {0x3FFF, 0x8000000000000000ull});") == 1, "fld1 pushes the constant 1.0");
    Check(Count(source, "rx::X87Push(ctx, {0, 0});") == 1, "fldz pushes the constant 0.0");
    Check(Count(source, "rx::X87Push(ctx, rx::X87Operand(ctx, 2));") == 1, "fld st(2) pushes a copy of ST(2)");
    Check(Count(source, "rx::X87Push(ctx, rx::X87FromF32(ctx, rx::LoadShared<std::uint32_t>(ea)));") == 1, "fld dword converts the 32-bit memory operand");
    Check(Count(source, "rx::X87Push(ctx, rx::X87FromF64(ctx, rx::LoadShared<std::uint64_t>(ea)));") == 1, "fld qword converts the 64-bit memory operand");
    Check(Count(source, "rx::X87Push(ctx, rx::X87Value{rx::LoadShared<std::uint16_t>(ea + 8), rx::LoadShared<std::uint64_t>(ea)});") == 1, "fld xword loads the 80-bit image");
    Check(Count(source, "rx::X87Push(ctx, rx::X87FromInt(static_cast<std::int64_t>(static_cast<std::int64_t>(rx::LoadShared<std::uint64_t>(ea)))));") == 1, "fild qword sign-extends 64 bits");
    Check(Count(source, "rx::X87Push(ctx, rx::X87FromInt(static_cast<std::int64_t>(static_cast<std::int32_t>(rx::LoadShared<std::uint32_t>(ea)))));") == 1, "fild dword sign-extends 32 bits");
    Check(Count(source, "rx::StoreShared<std::uint32_t>(ea, static_cast<std::uint32_t>(rx::X87ToInteger(ctx, 32, true)));") == 1, "fisttp truncates");
    Check(Count(source, "rx::StoreShared<std::uint64_t>(ea, static_cast<std::uint64_t>(rx::X87ToInteger(ctx, 64, false)));") == 1, "fistp rounds");
    Check(Count(source, "rx::StoreShared<std::uint32_t>(ea, static_cast<std::uint32_t>(rx::X87ToInteger(ctx, 32, false)));") == 1, "fist rounds without popping");
    Check(Count(source, "rx::StoreShared<std::uint32_t>(ea, static_cast<std::uint32_t>(rx::X87ToFloat<32>(ctx, rx::X87Operand(ctx, 0))));") == 1, "fst dword rounds ST(0) to 32 bits");
    Check(Count(source, "rx::StoreShared<std::uint64_t>(ea, static_cast<std::uint64_t>(rx::X87ToFloat<64>(ctx, rx::X87Operand(ctx, 0))));") == 2, "fst and fstp qword round ST(0) to 64 bits");
    Check(Count(source, "rx::StoreShared<std::uint64_t>(ea, static_cast<std::uint64_t>(top.significand));") == 1 &&
          Count(source, "rx::StoreShared<std::uint16_t>(ea + 8, static_cast<std::uint16_t>(top.signExp)); rx::X87ClearCondition1(ctx); }") == 1, "fstp xword stores the 80-bit image");
    Check(Count(source, "rx::X87Store(ctx, 1, rx::X87Operand(ctx, 0)); rx::X87Pop(ctx);") == 1, "fstp st(1) copies and pops");
    Check(Count(source, "rx::X87Store(ctx, 1, rx::X87Operand(ctx, 0));") == 2, "fst st(1) copies without popping");
    Check(Count(source, "rx::X87ClearCondition1(ctx); rx::X87Pop(ctx);") == 1, "fstp st(0) only pops");
    Check(Count(source, "rx::X87Exchange(ctx, 1);") == 1 && Count(source, "rx::X87Exchange(ctx, 2);") == 1, "fxch exchanges ST(0) with ST(i)");
    Check(Count(source, "rx::X87Sign<false>(ctx);") == 1 && Count(source, "rx::X87Sign<true>(ctx);") == 1, "fchs and fabs change the sign of ST(0)");
    Check(Count(source, "rx::X87Reset(ctx);") == 1 && Count(source, "rx::X87ClearExceptions(ctx);") == 1, "fninit and fnclex reset the model");
    Check(Count(source, "if (flags.zf) { rx::X87Copy(ctx, 0, rx::X87Operand(ctx, 2)); }") == 1, "fcmove tests ZF");
    Check(Count(source, "if (flags.cf) { rx::X87Copy(ctx, 0, rx::X87Operand(ctx, 2)); }") == 1, "fcmovb tests CF");
    Check(Count(source, "if (flags.cf && ! flags.zf) { rx::X87Copy(ctx, 0, rx::X87Operand(ctx, 1)); }") == 1, "fcmovnbe tests CF and ZF");
    Check(Count(source, "if (!flags.cf) { rx::X87Copy(ctx, 0, rx::X87Operand(ctx, 0)); }") == 1, "fcmovnb tests CF");
    Check(Count(source, "if (!flags.zf) { rx::X87Copy(ctx, 0, rx::X87Operand(ctx, 1)); }") == 1, "fcmovne tests ZF");
    Check(Count(source, "flags.zf = compared.zf; flags.pf = compared.pf; flags.cf = compared.cf; flags.of = false; flags.sf = false; flags.af = false; }") == 2, "fucomi and fucomip write EFLAGS");
    Check(Count(source, "rx::X87CompareEflags(ctx, rx::X87Operand(ctx, 0), rx::X87Operand(ctx, 1));") == 1, "fucomi compares ST(0) with ST(1)");
    Check(Count(source, "rx::X87CompareEflags(ctx, rx::X87Operand(ctx, 0), rx::X87Operand(ctx, 2));") == 1, "fucomip compares ST(0) with ST(2)");
    Check(Count(source, "rx::X87CompareStatus(ctx, true, rx::X87Operand(ctx, 0), rx::X87Operand(ctx, 1));") == 2, "fcom and fcomp are ordered and write C0 C2 C3");
    Check(Count(source, "rx::X87CompareStatus(ctx, false, rx::X87Operand(ctx, 0), rx::X87Operand(ctx, 1));") == 1, "fucom is unordered");
    Check(Count(source, "rx::X87Compute(ctx, rx::X87Operation::Add, rx::X87Operand(ctx, 0), rx::X87FromF64(ctx, rx::LoadShared<std::uint64_t>(ea)), 0, false);") == 1, "fadd qword adds the memory operand to ST(0)");
    Check(Count(source, "rx::X87Compute(ctx, rx::X87Operation::Add, rx::X87Operand(ctx, 0), rx::X87Operand(ctx, 1), 0, false);") == 1, "fadd st(0), st(1) keeps ST(0)");
    Check(Count(source, "rx::X87Compute(ctx, rx::X87Operation::Add, rx::X87Operand(ctx, 1), rx::X87Operand(ctx, 0), 1, false);") == 1, "fadd st(1), st(0) writes ST(1)");
    Check(Count(source, "rx::X87Compute(ctx, rx::X87Operation::Add, rx::X87Operand(ctx, 1), rx::X87Operand(ctx, 0), 1, true);") == 1, "faddp writes ST(1) and pops");
    Check(Count(source, "rx::X87Compute(ctx, rx::X87Operation::Mul, rx::X87Operand(ctx, 0), rx::X87Operand(ctx, 0), 0, false);") == 1, "fmul st(0), st(0)");
    Check(Count(source, "rx::X87Compute(ctx, rx::X87Operation::Mul, rx::X87Operand(ctx, 2), rx::X87Operand(ctx, 0), 2, false);") == 1, "fmul st(2), st(0) writes ST(2)");
    Check(Count(source, "rx::X87Compute(ctx, rx::X87Operation::Mul, rx::X87Operand(ctx, 0), rx::X87FromF32(ctx, rx::LoadShared<std::uint32_t>(ea)), 0, false);") == 1, "fmul dword multiplies ST(0)");
    Check(Count(source, "rx::X87Compute(ctx, rx::X87Operation::Mul, rx::X87Operand(ctx, 1), rx::X87Operand(ctx, 0), 1, true);") == 1, "fmulp writes ST(1) and pops");
    Check(Count(source, "rx::X87Compute(ctx, rx::X87Operation::Sub, rx::X87Operand(ctx, 0), rx::X87Operand(ctx, 1), 0, false);") == 1, "fsub st(0), st(1)");
    Check(Count(source, "rx::X87Compute(ctx, rx::X87Operation::Sub, rx::X87Operand(ctx, 1), rx::X87Operand(ctx, 0), 0, false);") == 1, "fsubr st(0), st(1) subtracts the other way");
    Check(Count(source, "rx::X87Compute(ctx, rx::X87Operation::Sub, rx::X87Operand(ctx, 1), rx::X87Operand(ctx, 0), 1, false);") == 1, "fsub st(1), st(0) subtracts ST(0) from ST(1)");
    Check(Count(source, "rx::X87Compute(ctx, rx::X87Operation::Sub, rx::X87Operand(ctx, 0), rx::X87Operand(ctx, 1), 1, false);") == 1, "fsubr st(1), st(0) subtracts ST(1) from ST(0)");
    Check(Count(source, "rx::X87Compute(ctx, rx::X87Operation::Sub, rx::X87Operand(ctx, 1), rx::X87Operand(ctx, 0), 1, true);") == 1, "fsubp st(1)");
    Check(Count(source, "rx::X87Compute(ctx, rx::X87Operation::Sub, rx::X87Operand(ctx, 0), rx::X87Operand(ctx, 1), 1, true);") == 1, "fsubrp st(1)");
    Check(Count(source, "rx::X87Compute(ctx, rx::X87Operation::Div, rx::X87Operand(ctx, 1), rx::X87Operand(ctx, 0), 1, true);") == 1, "fdivp st(1)");
    Check(Count(source, "rx::X87Compute(ctx, rx::X87Operation::Div, rx::X87Operand(ctx, 0), rx::X87Operand(ctx, 1), 1, true);") == 1, "fdivrp st(1)");
    Check(Count(source, "rx::X87Compute(ctx, rx::X87Operation::Div, rx::X87Operand(ctx, 0), rx::X87FromF64(ctx, rx::LoadShared<std::uint64_t>(ea)), 0, false);") == 1, "fdiv qword divides ST(0) by the memory operand");
    Check(Count(source, "rx::X87Compute(ctx, rx::X87Operation::Div, rx::X87FromF32(ctx, rx::LoadShared<std::uint32_t>(ea)), rx::X87Operand(ctx, 0), 0, false);") == 1, "fdivr dword divides the memory operand by ST(0)");
    Check(Count(source, "rx::X87Compute(ctx, rx::X87Operation::Div, rx::X87Operand(ctx, 1), rx::X87Operand(ctx, 0), 0, false);") == 1, "fdivr st(0), st(1) divides ST(1) by ST(0)");
    Check(Count(source, "rx::X87Compute(ctx, rx::X87Operation::Sub, rx::X87Operand(ctx, 0), rx::X87FromInt(static_cast<std::int64_t>(static_cast<std::int32_t>(rx::LoadShared<std::uint32_t>(ea)))), 0, false);") == 1, "fisub dword");
    Check(Count(source, "rx::X87Compute(ctx, rx::X87Operation::Sub, rx::X87Operand(ctx, 0), rx::X87FromInt(static_cast<std::int64_t>(static_cast<std::int16_t>(rx::LoadShared<std::uint16_t>(ea)))), 0, false);") == 1, "fisub word");
    Check(Count(source, "rx::X87Compute(ctx, rx::X87Operation::Div, rx::X87Operand(ctx, 0), rx::X87FromInt(static_cast<std::int64_t>(static_cast<std::int32_t>(rx::LoadShared<std::uint32_t>(ea)))), 0, false);") == 1, "fidiv dword");
    Check(Count(source, "rx::X87Operand(ctx, 4294967") == 0, "every register operand is an ST index");
    Check(Count(source, "rx::Load<") == 0, "no x87 memory operand bypasses the shared-memory path");
    std::printf("  x87: %zu instructions over two functions, no stop stub\n", sizeof(Entry) / 2 + sizeof(Helper) / 2 - 0);
}

}

int main() {
    try {
        std::printf("rx_x87_test:\n");
        Forms();
    } catch (const std::exception& error) {
        std::printf("rx_x87_test: %s\n", error.what());
        return 1;
    }
    std::printf("rx_x87_test: ok\n");
    return 0;
}
