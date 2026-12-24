#include <relinker/analysis/X64ImageAnalysis.hpp>
#include <algorithm>
#include <array>
#include <cstring>
#include <limits>

namespace Relinker::Analysis {

namespace {

constexpr std::uint32_t kPtLoad = 1;
constexpr std::uint32_t kPtDynamic = 2;
constexpr std::int64_t kDtNull = 0;
constexpr std::int64_t kDtStrTab = 5;
constexpr std::int64_t kDtSymTab = 6;
constexpr std::int64_t kDtRela = 7;
constexpr std::int64_t kDtRelaSz = 8;
constexpr std::int64_t kDtStrSz = 10;
constexpr std::int64_t kDtSymEnt = 11;
constexpr std::int64_t kDtPltRelSz = 2;
constexpr std::int64_t kDtJmpRel = 23;
constexpr std::int64_t kDtOsJmpRel = 0x61000029;
constexpr std::int64_t kDtOsPltRelSz = 0x6100002d;
constexpr std::int64_t kDtOsRela = 0x6100002f;
constexpr std::int64_t kDtOsRelaSz = 0x61000031;
constexpr std::int64_t kDtOsStrTab = 0x61000035;
constexpr std::int64_t kDtOsStrSz = 0x61000037;
constexpr std::int64_t kDtOsSymTab = 0x61000039;
constexpr std::int64_t kDtOsSymEnt = 0x6100003b;
constexpr std::uint32_t kRx86Relative = 8;
constexpr std::uint32_t kRx8664 = 1;
constexpr std::uint32_t kRx86GlobDat = 6;
constexpr std::uint32_t kRx86Irelative = 37;
constexpr std::uint32_t kRx86JumpSlot = 7;

constexpr std::uint8_t kInvalid = 0xff;
constexpr std::uint8_t kImmZ = 0x09;
constexpr std::uint8_t kImmV = 0x0a;
constexpr std::uint8_t kGroupF6F7 = 0x0b;
constexpr std::uint8_t kMoffs = 0x0c;
constexpr std::uint8_t kEnter = 0x0d;
constexpr std::uint8_t kImm8Or16 = 0x0e;
constexpr std::uint8_t kExtrq = 0x0f;
constexpr std::uint8_t kPair16 = 0x10;
constexpr std::uint8_t kModrm = 0x80;

constexpr std::array<std::uint8_t, 256> kOneByte{[] {
    std::array<std::uint8_t, 256> table{};
    table.fill(0);
    const auto set = [&table](std::uint8_t opcode, std::uint8_t info) { table[opcode] = info; };
    for (std::uint8_t opcode = 0x00; opcode <= 0x3f; ++opcode) {
        const unsigned column = opcode & 7;
        set(opcode, column < 4 ? kModrm : column == 4 ? 1 : column == 5 ? kImmZ : kInvalid);
    }
    for (const std::uint8_t opcode : {0x60, 0x61, 0x62, 0x6c, 0x6d, 0x6e, 0x6f, 0x82, 0x9a, 0xc4, 0xc5, 0xce, 0xd4, 0xd5, 0xd6, 0xea})
        set(opcode, kInvalid);
    set(0x63, kModrm);
    set(0x68, kImmZ);
    set(0x69, kModrm | kImmZ);
    set(0x6a, 1);
    set(0x6b, kModrm | 1);
    for (std::uint8_t opcode = 0x70; opcode <= 0x7f; ++opcode) set(opcode, 1);
    set(0x80, kModrm | 1);
    set(0x81, kModrm | kImmZ);
    set(0x83, kModrm | 1);
    for (std::uint8_t opcode = 0x84; opcode <= 0x8f; ++opcode) set(opcode, kModrm);
    for (std::uint8_t opcode = 0xa0; opcode <= 0xa3; ++opcode) set(opcode, kMoffs);
    set(0xa8, 1);
    set(0xa9, kImmZ);
    for (std::uint8_t opcode = 0xb0; opcode <= 0xb7; ++opcode) set(opcode, 1);
    for (std::uint8_t opcode = 0xb8; opcode <= 0xbf; ++opcode) set(opcode, kImmV);
    set(0xc0, kModrm | 1);
    set(0xc1, kModrm | 1);
    set(0xc2, 2);
    set(0xcd, 1);
    set(0xc6, kModrm | kImm8Or16);
    set(0xc7, kModrm | kImmZ);
    set(0xc8, kEnter);
    for (std::uint8_t opcode = 0xd0; opcode <= 0xd3; ++opcode) set(opcode, kModrm);
    for (std::uint8_t opcode = 0xd8; opcode <= 0xdf; ++opcode) set(opcode, kModrm);
    for (std::uint8_t opcode = 0xe0; opcode <= 0xe7; ++opcode) set(opcode, 1);
    set(0xe8, 4);
    set(0xe9, 4);
    set(0xeb, 1);
    set(0xf6, kModrm | kGroupF6F7);
    set(0xf7, kModrm | kGroupF6F7);
    set(0xfe, kModrm);
    set(0xff, kModrm);
    return table;
}()};

constexpr std::array<std::uint8_t, 256> kTwoByte{[] {
    std::array<std::uint8_t, 256> table{};
    table.fill(kModrm);
    const auto set = [&table](std::uint8_t opcode, std::uint8_t info) { table[opcode] = info; };
    set(0x04, kInvalid);
    for (const std::uint8_t opcode : {0x05, 0x06, 0x07, 0x08, 0x09, 0x0b, 0x0e}) set(opcode, 0);
    set(0x0a, kInvalid);
    set(0x0c, kInvalid);
    set(0x0f, kModrm | 1);
    for (std::uint8_t opcode = 0x30; opcode <= 0x37; ++opcode) set(opcode, 0);
    set(0x38, 0);
    set(0x39, kInvalid);
    set(0x3a, 0);
    for (std::uint8_t opcode = 0x3b; opcode <= 0x3f; ++opcode) set(opcode, kInvalid);
    for (std::uint8_t opcode = 0x70; opcode <= 0x73; ++opcode) set(opcode, kModrm | 1);
    set(0x77, 0);
    set(0x78, kModrm | kExtrq);
    set(0x79, kModrm | kExtrq);
    set(0x7a, kInvalid);
    set(0x7b, kInvalid);
    for (std::uint8_t opcode = 0x80; opcode <= 0x8f; ++opcode) set(opcode, kImmZ);
    set(0xa0, 0);
    set(0xa1, 0);
    set(0xa2, 0);
    set(0xa4, kModrm | 1);
    set(0xa6, kInvalid);
    set(0xa7, kInvalid);
    set(0xa8, 0);
    set(0xa9, 0);
    set(0xaa, 0);
    set(0xac, kModrm | 1);
    set(0xba, kModrm | 1);
    for (std::uint8_t opcode = 0xc2; opcode <= 0xc6; ++opcode) set(opcode, kModrm | 1);
    for (std::uint8_t opcode = 0xc8; opcode <= 0xcf; ++opcode) set(opcode, 0);
    set(0xd4, kModrm | 1);
    set(0xf1, 0);
    set(0xff, kInvalid);
    return table;
}()};

constexpr std::array<std::uint8_t, 256> kThreeByte38{[] {
    std::array<std::uint8_t, 256> table{};
    table.fill(kModrm);
    table[0x0f] = kModrm | 1;
    table[0x15] = kModrm | 1;
    return table;
}()};

constexpr std::array<std::uint8_t, 256> kThreeByte3A{[] {
    std::array<std::uint8_t, 256> table{};
    table.fill(kModrm | 1);
    return table;
}()};

bool IsVexImmediate(std::uint8_t map, std::uint8_t opcode) {
    if (map == 4) return true;
    if (map == 3) return false;
    return (opcode >= 0x70 && opcode <= 0x73) || (opcode >= 0xc2 && opcode <= 0xc6);
}

std::uint32_t MemoryOperandSize(const Instruction& instruction, bool rep, bool repne, bool operandSize16) {
    if (instruction.Vex) return instruction.VectorWidth / 8;
    const std::uint8_t opcode = instruction.Opcode;
    const bool sized = operandSize16 || rep || repne;
    if (instruction.Map == 2) {
        switch (opcode) {
        case 0x10: case 0x11: case 0x28: case 0x29: case 0x2a: case 0x2b: case 0x2c: case 0x2d: case 0x2e: case 0x2f:
            if (rep) return 4;
            if (repne) return 8;
            return 16;
        case 0x6f: case 0x7f:
            return 16;
        case 0xd6:
            return 8;
        case 0xb6: case 0xbe:
            return 1;
        case 0xb7: case 0xbf:
            return operandSize16 ? 2 : instruction.Wide ? 8 : 4;
        default:
            break;
        }
        return sized ? 16 : 8;
    }
    if (instruction.Map != 1) return sized ? 16 : 8;
    switch (opcode) {
    case 0x00: case 0x02: case 0x08: case 0x0a: case 0x80: case 0x84: case 0x8a: case 0x88: case 0xc6: case 0xd0: case 0xd1:
    case 0xd2: case 0xd3: case 0xf6: case 0xfe:
        return operandSize16 ? 2 : 1;
    case 0xa0: case 0xa1: case 0xa2: case 0xa3:
        return instruction.Wide ? 8 : operandSize16 ? 2 : 4;
    default:
        break;
    }
    return instruction.Wide ? 8 : operandSize16 ? 2 : 4;
}

std::vector<std::uint64_t> PaddedStarts(const std::span<const std::uint8_t> bytes, const std::vector<ImageSegment>& segments) {
    std::vector<std::uint64_t> starts;
    for (const auto& segment : segments) {
        if (!segment.Executable() || segment.Offset > bytes.size() || segment.FileSize > bytes.size() - segment.Offset || segment.FileSize < 32) continue;
        const auto* begin = bytes.data() + segment.Offset;
        std::uint64_t address = segment.Address + (16 - segment.Address % 16) % 16 + 16;
        for (; address + 16 <= segment.Address + segment.FileSize; address += 16)
            if (begin[static_cast<std::size_t>(address - segment.Address) - 1] == 0xcc) starts.push_back(address);
    }
    std::sort(starts.begin(), starts.end());
    starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
    return starts;
}

bool IsLegacyPrefix(std::uint8_t byte) {
    return byte == 0x66 || byte == 0xf2 || byte == 0xf3 || byte == 0x67 || byte == 0xf0 || byte == 0x2e || byte == 0x36 || byte == 0x3e || byte == 0x26 || byte == 0x64 || byte == 0x65;
}

}

X64Image::X64Image(std::span<const std::uint8_t> imageBytes) : bytes(imageBytes) {
    parse();
}

std::uint64_t X64Image::readU64(std::size_t offset) const {
    std::uint64_t value = 0;
    for (unsigned index = 0; index < 8; ++index) value |= static_cast<std::uint64_t>(bytes[offset + index]) << (8 * index);
    return value;
}

std::uint32_t X64Image::readU32(std::size_t offset) const {
    return static_cast<std::uint32_t>(bytes[offset]) | static_cast<std::uint32_t>(bytes[offset + 1]) << 8 | static_cast<std::uint32_t>(bytes[offset + 2]) << 16 | static_cast<std::uint32_t>(bytes[offset + 3]) << 24;
}

std::uint16_t X64Image::readU16(std::size_t offset) const {
    return static_cast<std::uint16_t>(bytes[offset] | bytes[offset + 1] << 8);
}

void X64Image::parse() {
    if (bytes.size() < 64 || bytes[0] != 0x7f || bytes[1] != 'E' || bytes[2] != 'L' || bytes[3] != 'F' || bytes[4] != 2 || bytes[5] != 1 || readU16(18) != 62) return;
    x64Elf = true;
    const std::uint64_t headerOffset = readU64(0x20);
    const std::uint64_t entrySize = readU16(0x36);
    std::uint64_t count = readU16(0x38);
    if (count == 0xffff) {
        const std::uint64_t sectionOffset = readU64(0x28);
        if (readU16(0x3a) >= 44 && sectionOffset + 44 <= bytes.size()) count = readU32(static_cast<std::size_t>(sectionOffset) + 0x2c);
    }
    CodeRange dynamic{};
    for (std::uint64_t index = 0; index < count; ++index) {
        const std::uint64_t header = headerOffset + index * entrySize;
        if (header > bytes.size() || bytes.size() - header < 56) break;
        const std::uint32_t type = readU32(static_cast<std::size_t>(header));
        ImageSegment segment;
        segment.Flags = readU32(static_cast<std::size_t>(header) + 4);
        segment.Offset = readU64(static_cast<std::size_t>(header) + 8);
        segment.Address = readU64(static_cast<std::size_t>(header) + 16);
        segment.FileSize = readU64(static_cast<std::size_t>(header) + 32);
        segment.MemorySize = readU64(static_cast<std::size_t>(header) + 40);
        if (type == kPtLoad) segments.push_back(segment);
        else if (type == kPtDynamic) dynamic = {segment.Address, segment.Address + segment.FileSize};
    }
    std::stable_sort(segments.begin(), segments.end(), [](const ImageSegment& left, const ImageSegment& right) { return left.Address < right.Address; });
    if (dynamic.End <= dynamic.Begin) return;
    const auto offset = fileOffsetOf(dynamic.Begin);
    if (!offset || *offset > bytes.size() || dynamic.End - dynamic.Begin > bytes.size() - *offset) return;
    const std::size_t end = static_cast<std::size_t>(*offset + (dynamic.End - dynamic.Begin));
    for (std::size_t position = static_cast<std::size_t>(*offset); position + 16 <= end; position += 16) {
        const std::int64_t tag = static_cast<std::int64_t>(readU64(position));
        const std::uint64_t value = readU64(position + 8);
        if (tag == kDtNull) break;
        switch (tag) {
        case kDtStrTab: case kDtOsStrTab: stringTable = value; break;
        case kDtStrSz: case kDtOsStrSz: stringTableSize = value; break;
        case kDtSymTab: case kDtOsSymTab: symbolTable = value; break;
        case kDtSymEnt: case kDtOsSymEnt: symbolEntrySize = value; break;
        case kDtRela: case kDtOsRela: relativeRelocations = value; break;
        case kDtRelaSz: case kDtOsRelaSz: relativeRelocationsSize = value; break;
        case kDtJmpRel: case kDtOsJmpRel: pltRelocations = value; break;
        case kDtPltRelSz: case kDtOsPltRelSz: pltRelocationsSize = value; break;
        default: break;
        }
    }
}

bool X64Image::IsExecutableAddress(std::uint64_t address) const {
    for (const auto& segment : segments)
        if (segment.Executable() && address >= segment.Address && address - segment.Address < segment.MemorySize) return true;
    return false;
}

std::optional<std::uint64_t> X64Image::fileOffsetOf(std::uint64_t address) const {
    for (const auto& segment : segments)
        if (address >= segment.Address && address - segment.Address < segment.FileSize) return segment.Offset + (address - segment.Address);
    return std::nullopt;
}

std::optional<std::uint64_t> X64Image::OffsetOf(std::uint64_t address) const {
    return fileOffsetOf(address);
}

std::optional<std::uint64_t> X64Image::AddressOf(std::uint64_t offset) const {
    for (const auto& segment : segments)
        if (offset >= segment.Offset && offset - segment.Offset < segment.FileSize) return segment.Address + (offset - segment.Offset);
    return std::nullopt;
}

std::span<const std::uint8_t> X64Image::Bytes(std::uint64_t address, std::uint64_t size) const {
    const auto offset = fileOffsetOf(address);
    if (!offset || *offset > bytes.size() || size > bytes.size() - *offset) return {};
    return bytes.subspan(static_cast<std::size_t>(*offset), static_cast<std::size_t>(size));
}

std::optional<std::uint64_t> X64Image::Read(std::uint64_t address, unsigned size) const {
    if (size == 0 || size > 8) return std::nullopt;
    const auto data = Bytes(address, size);
    if (data.empty()) return std::nullopt;
    std::uint64_t value = 0;
    for (unsigned index = 0; index < size; ++index) value |= static_cast<std::uint64_t>(data[index]) << (8 * index);
    return value;
}

std::vector<std::uint64_t> X64Image::FindBytes(std::span<const std::uint8_t> pattern, int executable) const {
    std::vector<std::uint64_t> found;
    if (pattern.empty()) return found;
    for (const auto& segment : segments) {
        if (executable >= 0 && segment.Executable() != (executable != 0)) continue;
        if (segment.Offset > bytes.size() || segment.FileSize > bytes.size() - segment.Offset) continue;
        const auto* begin = bytes.data() + segment.Offset;
        const std::size_t size = static_cast<std::size_t>(segment.FileSize);
        if (size < pattern.size()) continue;
        const auto* cursor = begin;
        const auto* end = begin + (size - (pattern.size() - 1));
        while (cursor < end) {
            const auto* hit = static_cast<const std::uint8_t*>(std::memchr(cursor, pattern[0], static_cast<std::size_t>(end - cursor)));
            if (!hit) break;
            if (std::memcmp(hit, pattern.data(), pattern.size()) == 0) found.push_back(segment.Offset + static_cast<std::uint64_t>(hit - begin));
            cursor = hit + 1;
        }
    }
    return found;
}

void X64Image::loadRelocations(bool plt) const {
    auto& loaded = plt ? pltRelocationsLoaded : relocationsLoaded;
    auto& table = plt ? pltRelocationTable : relocations;
    if (loaded) return;
    loaded = true;
    const std::uint64_t address = plt ? pltRelocations : relativeRelocations;
    const std::uint64_t size = plt ? pltRelocationsSize : relativeRelocationsSize;
    const auto offset = fileOffsetOf(address);
    if (!offset || size % 24 != 0 || *offset > bytes.size() || size > bytes.size() - *offset) return;
    const std::size_t count = static_cast<std::size_t>(size / 24);
    table.reserve(count);
    bool sorted = true;
    for (std::size_t index = 0; index < count; ++index) {
        const std::size_t position = static_cast<std::size_t>(*offset) + index * 24;
        Relocation relocation;
        relocation.Offset = readU64(position);
        const std::uint64_t info = readU64(position + 8);
        relocation.Type = static_cast<std::uint32_t>(info);
        relocation.Symbol = static_cast<std::uint32_t>(info >> 32);
        relocation.Addend = static_cast<std::int64_t>(readU64(position + 16));
        if (!table.empty() && table.back().Offset > relocation.Offset) sorted = false;
        table.push_back(relocation);
    }
    if (!sorted) std::stable_sort(table.begin(), table.end(), [](const Relocation& left, const Relocation& right) { return left.Offset < right.Offset; });
}

const std::vector<Relocation>& X64Image::Relocations() const {
    loadRelocations(false);
    return relocations;
}

std::vector<Relocation> X64Image::RelocationsAt(std::uint64_t address) const {
    loadRelocations(false);
    std::vector<Relocation> found;
    for (auto it = std::lower_bound(relocations.begin(), relocations.end(), address, [](const Relocation& relocation, std::uint64_t value) { return relocation.Offset < value; });
         it != relocations.end() && it->Offset == address; ++it)
        found.push_back(*it);
    return found;
}

std::vector<std::uint64_t> X64Image::RelocationOffsetsWithAddend(std::uint64_t addend) const {
    loadRelocations(false);
    std::vector<std::uint64_t> found;
    for (const auto& relocation : relocations)
        if (relocation.Addend == static_cast<std::int64_t>(addend)) found.push_back(relocation.Offset);
    return found;
}

std::optional<std::string_view> X64Image::SymbolName(std::uint32_t index) const {
    const auto table = fileOffsetOf(symbolTable);
    if (!table || symbolEntrySize != 24 || static_cast<std::uint64_t>(index) > (std::numeric_limits<std::uint64_t>::max)() / 24) return std::nullopt;
    const std::uint64_t entry = *table + static_cast<std::uint64_t>(index) * 24;
    if (entry > bytes.size() || bytes.size() - entry < 24) return std::nullopt;
    const std::uint32_t nameOffset = readU32(static_cast<std::size_t>(entry));
    const auto strings = fileOffsetOf(stringTable);
    if (!strings || nameOffset >= stringTableSize) return std::nullopt;
    const std::size_t start = static_cast<std::size_t>(*strings) + nameOffset;
    if (start >= bytes.size()) return std::nullopt;
    const std::size_t limit = std::min(bytes.size(), start + static_cast<std::size_t>(stringTableSize - nameOffset));
    const void* terminator = std::memchr(bytes.data() + start, 0, limit - start);
    if (!terminator) return std::nullopt;
    const auto* first = reinterpret_cast<const char*>(bytes.data() + start);
    return std::string_view(first, static_cast<std::size_t>(reinterpret_cast<const char*>(terminator) - first));
}

std::optional<std::uint64_t> X64Image::Value(std::uint64_t address) const {
    for (const auto& relocation : RelocationsAt(address)) {
        if (relocation.Type == kRx86Relative || relocation.Type == kRx86Irelative) return static_cast<std::uint64_t>(relocation.Addend);
        if (relocation.Type == kRx8664 || relocation.Type == kRx86GlobDat) {
            const auto table = fileOffsetOf(symbolTable);
            if (!table || symbolEntrySize != 24) return std::nullopt;
            const std::uint64_t entry = *table + static_cast<std::uint64_t>(relocation.Symbol) * symbolEntrySize;
            if (entry > bytes.size() || bytes.size() - entry < 24) return std::nullopt;
            if (readU16(static_cast<std::size_t>(entry) + 6) == 0) return std::nullopt;
            const std::uint64_t base = readU64(static_cast<std::size_t>(entry) + 8);
            const std::int64_t addend = relocation.Addend;
            if (addend < 0 ? base < static_cast<std::uint64_t>(-(addend + 1)) + 1 : base > (std::numeric_limits<std::uint64_t>::max)() - static_cast<std::uint64_t>(addend)) return std::nullopt;
            return base + static_cast<std::uint64_t>(addend);
        }
        if (relocation.Type != 0) return std::nullopt;
    }
    return Read(address, 8);
}

bool X64Image::InRelocationTable(std::uint64_t address, std::uint64_t size) const {
    if (address + size < size) return false;
    const auto inside = [&](std::uint64_t table, std::uint64_t length) { return length != 0 && address < table + length && table < address + size; };
    return inside(relativeRelocations, relativeRelocationsSize) || inside(pltRelocations, pltRelocationsSize);
}

void X64Image::loadLeaReferences() const {
    if (leaLoaded) return;
    leaLoaded = true;
    for (const auto& segment : segments) {
        if (!segment.Executable() || segment.Offset > bytes.size() || segment.FileSize > bytes.size() - segment.Offset || segment.FileSize < 7) continue;
        const std::size_t begin = static_cast<std::size_t>(segment.Offset);
        const std::size_t end = begin + static_cast<std::size_t>(segment.FileSize);
        for (std::size_t position = begin + 1; position + 5 < end; ++position) {
            if (bytes[position] != 0x8d || (bytes[position + 1] & 0xc7) != 0x05) continue;
            std::uint8_t rex = 0;
            std::size_t start = position;
            if ((bytes[position - 1] & 0xf0) == 0x40) { rex = bytes[position - 1]; start = position - 1; }
            if (start > begin && bytes[start - 1] == 0x67) continue;
            const std::uint32_t displacement = static_cast<std::uint32_t>(bytes[position + 2]) | bytes[position + 3] << 8 | bytes[position + 4] << 16 | bytes[position + 5] << 24;
            RipReference reference;
            reference.Site = segment.Address + (start - begin);
            reference.Target = segment.Address + (position + 6 - begin) + static_cast<std::int32_t>(displacement);
            reference.Register = ((bytes[position + 1] >> 3) & 7) + (((rex >> 2) & 1) << 3);
            reference.Wide = (rex & 8) != 0;
            leaReferences.push_back(reference);
        }
    }
}

const std::vector<RipReference>& X64Image::LeaReferences() const {
    loadLeaReferences();
    return leaReferences;
}

std::vector<std::uint64_t> X64Image::RipReferencesTo(std::uint64_t target) const {
    std::vector<std::uint64_t> found;
    for (const auto& segment : segments) {
        if (!segment.Executable() || segment.Offset > bytes.size() || segment.FileSize > bytes.size() - segment.Offset || segment.FileSize < 5) continue;
        const std::size_t begin = static_cast<std::size_t>(segment.Offset);
        const std::size_t end = begin + static_cast<std::size_t>(segment.FileSize);
        for (std::size_t position = begin; position + 5 <= end; ++position) {
            if ((bytes[position] & 0xc7) != 0x05) continue;
            const std::uint32_t displacement = static_cast<std::uint32_t>(bytes[position + 1]) | bytes[position + 2] << 8 | bytes[position + 3] << 16 | bytes[position + 4] << 24;
            const std::uint64_t next = segment.Address + (position + 5 - begin) + static_cast<std::int32_t>(displacement);
            if (next == target || next + 1 == target || next + 4 == target) found.push_back(segment.Address + (position - begin));
        }
    }
    return found;
}

void X64Image::loadDirectBranches() const {
    if (branchesLoaded) return;
    branchesLoaded = true;
    for (const auto& segment : segments) {
        if (!segment.Executable() || segment.Offset > bytes.size() || segment.FileSize > bytes.size() - segment.Offset || segment.FileSize < 5) continue;
        const std::size_t begin = static_cast<std::size_t>(segment.Offset);
        const std::size_t end = begin + static_cast<std::size_t>(segment.FileSize);
        for (std::size_t position = begin; position + 5 <= end; ++position) {
            if (bytes[position] != 0xe8 && bytes[position] != 0xe9) continue;
            const std::uint32_t displacement = static_cast<std::uint32_t>(bytes[position + 1]) | bytes[position + 2] << 8 | bytes[position + 3] << 16 | bytes[position + 4] << 24;
            const std::uint64_t target = segment.Address + (position + 5 - begin) + static_cast<std::int32_t>(displacement);
            if (!IsExecutableAddress(target)) continue;
            directBranches.push_back({segment.Address + (position - begin), target, bytes[position] == 0xe8});
        }
    }
}

const std::vector<Branch>& X64Image::DirectBranches() const {
    loadDirectBranches();
    return directBranches;
}

std::vector<Branch> X64Image::BranchesTo(std::uint64_t target) const {
    loadDirectBranches();
    std::vector<Branch> found;
    for (const auto& branch : directBranches)
        if (branch.Target == target) found.push_back(branch);
    return found;
}

void X64Image::loadFunctionStarts() const {
    if (functionStartsLoaded) return;
    functionStartsLoaded = true;
    loadDirectBranches();
    functionStarts = PaddedStarts(bytes, segments);
    for (const auto& branch : directBranches) functionStarts.push_back(branch.Target);
    std::sort(functionStarts.begin(), functionStarts.end());
    functionStarts.erase(std::unique(functionStarts.begin(), functionStarts.end()), functionStarts.end());
}

const std::vector<std::uint64_t>& X64Image::FunctionStarts() const {
    loadFunctionStarts();
    return functionStarts;
}

std::uint64_t X64Image::executableEnd(std::uint64_t address) const {
    for (const auto& segment : segments)
        if (segment.Executable() && address >= segment.Address && address - segment.Address < segment.MemorySize) return segment.Address + segment.MemorySize;
    return address;
}

void X64Image::loadFunctionRanges() const {
    if (functionRangesLoaded) return;
    functionRangesLoaded = true;
    const auto starts = PaddedStarts(bytes, segments);
    for (std::size_t index = 0; index < starts.size(); ++index)
        functionRanges.push_back({starts[index], index + 1 < starts.size() ? starts[index + 1] : executableEnd(starts[index])});
}

bool X64Image::HasFunctionRanges() const {
    loadFunctionRanges();
    return !functionRanges.empty();
}

const std::vector<CodeRange>& X64Image::FunctionRanges() const {
    loadFunctionRanges();
    return functionRanges;
}

std::optional<CodeRange> X64Image::FunctionContaining(std::uint64_t address) const {
    loadFunctionRanges();
    auto it = std::upper_bound(functionRanges.begin(), functionRanges.end(), address, [](std::uint64_t value, const CodeRange& range) { return value < range.Begin; });
    if (it == functionRanges.begin()) return std::nullopt;
    --it;
    if (address >= it->End) return std::nullopt;
    return *it;
}

void X64Image::loadPltStubs() const {
    if (pltLoaded) return;
    pltLoaded = true;
    loadRelocations(true);
    for (const auto& segment : segments) {
        if (!segment.Executable() || segment.Offset > bytes.size() || segment.FileSize > bytes.size() - segment.Offset || segment.FileSize < 16) continue;
        const auto* begin = bytes.data() + segment.Offset;
        const std::size_t size = static_cast<std::size_t>(segment.FileSize);
        for (std::size_t position = 0; position + 16 <= size; position += 1) {
            const auto* code = begin + position;
            if (code[0] != 0xff || code[1] != 0x25 || code[6] != 0x68 || code[11] != 0xe9) continue;
            const std::uint64_t stub = segment.Address + position;
            const std::int32_t jump = static_cast<std::int32_t>(static_cast<std::uint32_t>(code[12]) | code[13] << 8 | code[14] << 16 | code[15] << 24);
            const std::uint64_t resolver = stub + 17 + static_cast<std::int64_t>(jump);
            if (!IsExecutableAddress(resolver) || resolver >= stub) continue;
            PltStub entry;
            entry.Address = stub;
            entry.GotSlot = stub + 6 + static_cast<std::int32_t>(static_cast<std::uint32_t>(code[2]) | code[3] << 8 | code[4] << 16 | code[5] << 24);
            const auto relocation = std::lower_bound(pltRelocationTable.begin(), pltRelocationTable.end(), entry.GotSlot, [](const Relocation& candidate, std::uint64_t value) { return candidate.Offset < value; });
            if (relocation != pltRelocationTable.end() && relocation->Offset == entry.GotSlot && relocation->Type == kRx86JumpSlot) {
                entry.Symbol = relocation->Symbol;
                if (const auto name = SymbolName(relocation->Symbol)) entry.Name = std::string(*name);
            } else if (Read(entry.GotSlot, 8) != stub + 6) continue;
            pltStubs.push_back(std::move(entry));
            position += 15;
        }
    }
}

const std::vector<PltStub>& X64Image::PltStubs() const {
    loadPltStubs();
    return pltStubs;
}

namespace {

bool WritesNoGeneralRegister(const Instruction& instruction) {
    if (instruction.Vex) return instruction.Map != 2 || instruction.Opcode != 0x7e;
    if (instruction.Map == 2) {
        if (instruction.Opcode == 0x7e || instruction.Opcode == 0x6f || instruction.Opcode == 0xa2 || instruction.Opcode == 0x31 || instruction.Opcode == 0x33 || instruction.Opcode == 0x30) return false;
        return true;
    }
    if (instruction.Map != 1) return true;
    const std::uint8_t opcode = instruction.Opcode;
    return (opcode >= 0x38 && opcode <= 0x3f) || opcode == 0x84 || opcode == 0x85 || (opcode >= 0x70 && opcode <= 0x7f) || opcode == 0x90
        || opcode == 0x9c || opcode == 0x9d || opcode == 0x9e || opcode == 0x9f || opcode == 0xa8 || opcode == 0xa9
        || (opcode >= 0x50 && opcode <= 0x57) || opcode == 0xe9 || opcode == 0xeb || (opcode >= 0xec && opcode <= 0xef)
        || opcode == 0xf4 || opcode == 0xfa || opcode == 0xfb || opcode == 0xc3 || opcode == 0xc2 || opcode == 0xca || opcode == 0xcb
        || opcode == 0x0f;
}


}

std::string HexAddress(const std::uint64_t value) {
    std::string text = "0x";
    const char digits[] = "0123456789abcdef";
    bool started = false;
    for (int shift = 60; shift >= 0; shift -= 4) {
        const unsigned digit = static_cast<unsigned>((value >> shift) & 15);
        if (digit != 0 || started || shift == 0) {
            text += digits[digit];
            started = true;
        }
    }
    return text;
}

void ConstantTracker::Reset() {
    for (auto& value : registers) value = {};
}

void ConstantTracker::Step(const Instruction& instruction) {
    unsigned destination = 0;
    unsigned source = 0;
    std::uint64_t value = 0;
    if (IsMovabs(instruction, destination, value)) { registers[destination] = {TrackedKind::Immediate, value, instruction.Address + 2}; return; }
    if (IsLeaRip(instruction, destination, value)) { registers[destination] = {TrackedKind::Global, value, instruction.Address + instruction.Length - 4}; return; }
    const bool plain = IsPlainInteger(instruction);
    if (plain && instruction.HasModrm && instruction.Mod == 3 && (instruction.Opcode == 0x31 || instruction.Opcode == 0x29 || instruction.Opcode == 0x33 || instruction.Opcode == 0x2b)
        && instruction.RegisterOperand() == instruction.RmOperand()) { registers[instruction.RmOperand()] = {TrackedKind::Immediate, 0, instruction.Address}; return; }
    if (plain && !instruction.HasModrm && (instruction.Opcode & 0xf8) == 0xb8) {
        const unsigned index = (instruction.Opcode & 7) + ((instruction.Rex & 1) << 3);
        const std::uint64_t mask = instruction.ImmediateSize == 2 ? 0xffff : 0xffffffff;
        registers[index] = {TrackedKind::Immediate, instruction.Immediate & mask, instruction.Address + instruction.Length - instruction.ImmediateSize};
        return;
    }
    if (plain && instruction.Wide && instruction.Opcode == 0xc7 && instruction.HasModrm && instruction.Mod == 3 && instruction.Reg == 0) {
        registers[instruction.RmOperand()] = {TrackedKind::Immediate, static_cast<std::uint64_t>(static_cast<std::int32_t>(instruction.Immediate)), instruction.Address + instruction.Length - instruction.ImmediateSize};
        return;
    }
    if (IsRegToRegMove(instruction, destination, source)) { registers[destination] = registers[source]; return; }
    if (plain && (instruction.Opcode == 0x8b || instruction.Opcode == 0x89) && instruction.HasModrm) {
        if (instruction.Mod == 3) {
            const bool load = instruction.Opcode == 0x8b;
            const unsigned from = load ? instruction.RmOperand() : instruction.RegisterOperand();
            const unsigned to = load ? instruction.RegisterOperand() : instruction.RmOperand();
            registers[to] = registers[from].Kind == TrackedKind::Immediate ? TrackedValue{TrackedKind::Immediate, registers[from].Value & 0xffffffff, registers[from].Source} : TrackedValue{};
        } else if (instruction.Opcode == 0x8b) registers[instruction.RegisterOperand()] = {};
        return;
    }
    if (IsReturn(instruction)) return;
    if (plain && (instruction.Opcode == 0xe8 || instruction.Opcode == 0x9a)) {
        for (const auto index : kVolatileRegisters) registers[index] = {};
        return;
    }
    bool indirectCall = false;
    if (IsIndirectBranch(instruction, indirectCall)) {
        if (indirectCall) for (const auto index : kVolatileRegisters) registers[index] = {};
        return;
    }
    if (plain && (instruction.Opcode & 0xf8) == 0x58) { registers[(instruction.Opcode & 7) + ((instruction.Rex & 1) << 3)] = {}; return; }
    if (plain && instruction.Opcode == 0xff && instruction.HasModrm && instruction.Reg <= 1) { registers[instruction.RmOperand()] = {}; return; }
    if (WritesNoGeneralRegister(instruction)) return;
    bool handled = false;
    if (instruction.Map == 1 && instruction.HasModrm) {
        const std::uint8_t opcode = instruction.Opcode;
        bool registerDestination = false;
        bool memoryDestination = false;
        if ((opcode & 0xc4) == 0 && (opcode >> 3) < 7) {
            if (opcode & 2) registerDestination = true;
            else memoryDestination = true;
            handled = true;
        }
        switch (opcode) {
        case 0x8d: case 0x69: case 0x6b: case 0x63: case 0x8a: case 0x86: case 0x87: registerDestination = true; handled = true; break;
        case 0x80: case 0x81: case 0x82: case 0x83: case 0xc0: case 0xc1: case 0xfe: case 0xd0: case 0xd1: case 0xd2: case 0xd3: memoryDestination = true; handled = true; break;
        case 0x88: case 0xc6: case 0xc7: if (instruction.Mod == 3) memoryDestination = true; handled = true; break;
        case 0xf6: case 0xf7:
            if (instruction.Reg >= 4) { registers[0] = {}; registers[2] = {}; }
            else memoryDestination = true;
            handled = true;
            break;
        default:
            if (opcode >= 0xd8 && opcode <= 0xdf) handled = true;
            break;
        }
        if (registerDestination) registers[instruction.RegisterOperand()] = {};
        if (memoryDestination) registers[instruction.RmOperand()] = {};
    } else if (instruction.Map == 2 && instruction.HasModrm) {
        const std::uint8_t opcode = instruction.Opcode;
        const bool registerDestination = opcode == 0xaf || (opcode >= 0xb6 && opcode <= 0xbf) || opcode == 0x7e || opcode == 0xb8 || (opcode >= 0x40 && opcode <= 0x4f) || opcode == 0xc0 || opcode == 0xc1 || opcode == 0xb0 || opcode == 0xb1;
        const bool memoryDestination = (opcode >= 0x90 && opcode <= 0x9f) || opcode == 0xa3 || opcode == 0xab || opcode == 0xb3 || opcode == 0xbb || opcode == 0xba || opcode == 0xc0 || opcode == 0xc1 || opcode == 0xb0 || opcode == 0xb1 || (opcode == 0xae && instruction.Reg == 3);
        if (registerDestination) registers[instruction.RegisterOperand()] = {};
        if (memoryDestination) registers[instruction.RmOperand()] = {};
        if ((opcode >= 0x30 && opcode <= 0x37 && opcode != 0x36) || opcode == 0xa2 || opcode == 0xb0 || opcode == 0xb1) { registers[0] = {}; registers[2] = {}; }
        handled = registerDestination || memoryDestination || (opcode >= 0x30 && opcode <= 0x37) || opcode == 0x0d || (opcode >= 0x18 && opcode <= 0x1f) || opcode == 0xc3 || opcode == 0xc2
            || (opcode >= 0xc4 && opcode <= 0xc6) || opcode == 0x2b || opcode == 0xe7 || opcode == 0xae || (opcode >= 0x60 && opcode <= 0x73) || (opcode >= 0x10 && opcode <= 0x17)
            || (opcode >= 0x28 && opcode <= 0x2f) || (opcode >= 0x50 && opcode <= 0x5f) || (opcode >= 0x74 && opcode <= 0x7d) || (opcode >= 0xa4 && opcode <= 0xaf) || opcode >= 0xd0;
    }
    if (!handled) for (auto& entry : registers) entry = {};
}

bool X64Image::Decode(std::uint64_t address, Instruction& instruction) const {
    return DecodeBytes(Bytes(address, 15), address, instruction);
}

bool X64Image::DecodeBytes(std::span<const std::uint8_t> code, std::uint64_t address, Instruction& instruction) {
    instruction = Instruction{};
    instruction.Address = address;
    std::size_t position = 0;
    bool operandSize16 = false;
    bool repne = false;
    bool rep = false;
    bool addressSize = false;
    std::uint8_t rex = 0;
    while (position < code.size()) {
        const std::uint8_t byte = code[position++];
        if (IsLegacyPrefix(byte)) {
            if (byte == 0x66) operandSize16 = true;
            else if (byte == 0xf2) repne = true;
            else if (byte == 0xf3) rep = true;
            else if (byte == 0x67) addressSize = true;
            rex = 0;
            if (position > 8) return false;
        } else if ((byte & 0xf0) == 0x40) rex = byte;
        else {
            position -= 1;
            break;
        }
    }
    if (position >= code.size()) return false;
    bool wide = (rex & 8) != 0;
    std::uint8_t opcode = code[position++];
    std::uint8_t map = 1;
    bool vex = false;
    unsigned vectorWidth = 0;
    if (opcode == 0x0f) {
        if (position >= code.size()) return false;
        opcode = code[position++];
        if (opcode == 0x38 || opcode == 0x3a) {
            map = opcode == 0x38 ? 3 : 4;
            if (position >= code.size()) return false;
            opcode = code[position++];
        } else map = 2;
    } else if (opcode == 0xc4 || opcode == 0xc5 || opcode == 0x62
               || (opcode == 0x8f && position < code.size() && (code[position] & 0x1f) >= 8 && (code[position] & 0x1f) <= 10)) {
        const std::size_t headerLength = opcode == 0xc5 ? 1 : opcode == 0x62 ? 3 : 2;
        if (position + headerLength >= code.size()) return false;
        const std::uint8_t first = code[position];
        const std::uint8_t second = headerLength == 3 ? code[position + 1] : 0;
        const std::uint8_t third = headerLength == 3 ? code[position + 2] : first;
        if (opcode == 0xc5) { map = 2; vectorWidth = 128; }
        else {
            const unsigned encodedMap = first & (opcode == 0x62 ? 0x0f : 0x1f);
            if (opcode == 0x8f) {
                map = static_cast<std::uint8_t>(encodedMap - 6);
            } else {
                if (encodedMap < 1 || encodedMap > 3) return false;
                map = static_cast<std::uint8_t>(encodedMap + 1);
            }
            if (opcode == 0x62) vectorWidth = (third & 0x60) == 0x40 ? 256 : (third & 0x60) != 0 ? 512 : 128;
            else vectorWidth = (third & 4) ? 256 : 128;
            wide = (second & 0x80) != 0;
        }
        position += headerLength;
        opcode = code[position++];
        vex = true;
    }
    const auto& table = map == 1 ? kOneByte : map == 2 ? kTwoByte : map == 3 ? kThreeByte38 : kThreeByte3A;
    const std::uint8_t info = table[opcode];
    if (info == kInvalid) return false;
    instruction.Map = map;
    instruction.Opcode = opcode;
    instruction.Rex = rex;
    instruction.Vex = vex;
    instruction.VectorWidth = vectorWidth;
    instruction.Wide = wide;
    bool hasModrm = (info & kModrm) != 0;
    std::uint8_t special = info & 0x7f;
    if (vex) {
        hasModrm = true;
        special = IsVexImmediate(map, opcode) ? 1 : 0;
    } else if (special == kExtrq) special = (operandSize16 || repne) && !(operandSize16 && repne) && !rep ? kPair16 : 0;
    instruction.HasModrm = hasModrm;
    instruction.OperandSize16 = operandSize16 && !wide;
    if (hasModrm) {
        if (position >= code.size()) return false;
        const std::uint8_t modrm = code[position++];
        instruction.Mod = modrm >> 6;
        instruction.Reg = (modrm >> 3) & 7;
        instruction.Rm = modrm & 7;
        if (!vex && map == 1 && ((instruction.Reg == 7 && (opcode == 0xff || opcode == 0xfe))
                                 || (instruction.Reg > 1 && (opcode == 0xfe || opcode == 0x8f))
                                 || (instruction.Reg == 1 && (opcode == 0xf6 || opcode == 0xf7)))) return false;
        if (instruction.Mod != 3) {
            if (instruction.Mod == 0 && instruction.Rm == 5 && !addressSize) {
                if (position + 4 > code.size()) return false;
                instruction.RipRelative = true;
                instruction.Displacement = static_cast<std::int32_t>(static_cast<std::uint32_t>(code[position]) | code[position + 1] << 8 | code[position + 2] << 16 | code[position + 3] << 24);
                position += 4;
            } else {
                unsigned displacement = instruction.Mod == 1 ? 1 : instruction.Mod == 2 ? 4 : 0;
                if (instruction.Rm == 4) {
                    if (position >= code.size()) return false;
                    const std::uint8_t sib = code[position++];
                    if (instruction.Mod == 0 && (sib & 7) == 5) displacement = 4;
                }
                if (position + displacement > code.size()) return false;
                position += displacement;
            }
        }
    }
    if (special != 0) {
        unsigned size = 0;
        switch (special) {
        case 1: size = 1; break;
        case 2: size = 2; break;
        case 4: size = 4; break;
        case 8: size = 8; break;
        case kImmZ: size = operandSize16 && !wide ? 2 : 4; break;
        case kImmV: size = wide ? 8 : operandSize16 ? 2 : 4; break;
        case kMoffs: size = addressSize ? 4 : 8; break;
        case kEnter: size = 3; break;
        case kImm8Or16: size = operandSize16 ? 2 : 1; break;
        case kPair16: size = 2; break;
        case kGroupF6F7:
            if (instruction.Reg > 1) break;
            size = opcode == 0xf6 ? 1 : operandSize16 && !wide ? 2 : 4;
            break;
        default: return false;
        }
        if (size != 0) {
            if (position + size > code.size()) return false;
            instruction.HasImmediate = true;
            instruction.ImmediateSize = size;
            for (unsigned index = 0; index < size; ++index) instruction.Immediate |= static_cast<std::uint64_t>(code[position + index]) << (8 * index);
            position += size;
        }
    }
    instruction.Length = static_cast<std::uint32_t>(position);
    if (instruction.Length > 15) return false;
    if (instruction.RipRelative) {
        instruction.RipTarget = instruction.Address + instruction.Length + static_cast<std::uint64_t>(static_cast<std::int64_t>(instruction.Displacement));
        instruction.MemoryOperandSize = instruction.Opcode == 0x8d && !vex ? 0 : MemoryOperandSize(instruction, rep, repne, operandSize16);
    }
    return true;
}

}
