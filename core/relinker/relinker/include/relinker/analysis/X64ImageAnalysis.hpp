#ifndef RELINKER_ANALYSIS_X64IMAGEANALYSIS_HPP
#define RELINKER_ANALYSIS_X64IMAGEANALYSIS_HPP

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Relinker::Analysis {

struct ImageSegment {
    std::uint64_t Address = 0;
    std::uint64_t Offset = 0;
    std::uint64_t FileSize = 0;
    std::uint64_t MemorySize = 0;
    std::uint32_t Flags = 0;
    [[nodiscard]] bool Executable() const { return (Flags & 1) != 0; }
};

struct Relocation {
    std::uint64_t Offset = 0;
    std::uint32_t Type = 0;
    std::uint32_t Symbol = 0;
    std::int64_t Addend = 0;
};

struct CodeRange {
    std::uint64_t Begin = 0;
    std::uint64_t End = 0;
};

struct RipReference {
    std::uint64_t Site = 0;
    std::uint64_t Target = 0;
    unsigned Register = 0;
    bool Wide = false;
};

struct Branch {
    std::uint64_t Site = 0;
    std::uint64_t Target = 0;
    bool Call = false;
};

struct PltStub {
    std::uint64_t Address = 0;
    std::uint64_t GotSlot = 0;
    std::optional<std::uint32_t> Symbol;
    std::string Name;
};

struct Instruction {
    std::uint64_t Address = 0;
    std::uint32_t Length = 0;
    std::uint8_t Map = 1;
    std::uint8_t Opcode = 0;
    bool Wide = false;
    bool OperandSize16 = false;
    bool Vex = false;
    unsigned VectorWidth = 0;
    std::uint8_t Rex = 0;
    bool HasModrm = false;
    std::uint8_t Mod = 0;
    std::uint8_t Reg = 0;
    std::uint8_t Rm = 0;
    bool RipRelative = false;
    std::int32_t Displacement = 0;
    std::uint64_t RipTarget = 0;
    std::uint32_t MemoryOperandSize = 0;
    bool HasImmediate = false;
    std::uint64_t Immediate = 0;
    std::uint32_t ImmediateSize = 0;

    [[nodiscard]] std::uint64_t Next() const { return Address + Length; }
    [[nodiscard]] unsigned RegisterOperand() const { return Reg + (((Rex >> 2) & 1) << 3); }
    [[nodiscard]] unsigned RmOperand() const { return Rm + ((Rex & 1) << 3); }
};

[[nodiscard]] inline bool IsPlainInteger(const Instruction& instruction) {
    return !instruction.Vex && instruction.Map == 1;
}

[[nodiscard]] inline bool IsRegToRegMove(const Instruction& instruction, unsigned& destination, unsigned& source) {
    if (!IsPlainInteger(instruction) || !instruction.Wide || !instruction.HasModrm || instruction.Mod != 3) return false;
    if (instruction.Opcode != 0x8b && instruction.Opcode != 0x89) return false;
    if (instruction.Opcode == 0x8b) { destination = instruction.RegisterOperand(); source = instruction.RmOperand(); }
    else { destination = instruction.RmOperand(); source = instruction.RegisterOperand(); }
    return true;
}

[[nodiscard]] inline bool IsMovabs(const Instruction& instruction, unsigned& register_, std::uint64_t& value) {
    if (!IsPlainInteger(instruction) || !instruction.Wide || instruction.Opcode < 0xb8 || instruction.Opcode > 0xbf) return false;
    register_ = (instruction.Opcode & 7) + ((instruction.Rex & 1) << 3);
    value = instruction.Immediate;
    return true;
}

[[nodiscard]] inline bool IsLeaRip(const Instruction& instruction, unsigned& register_, std::uint64_t& target) {
    if (!IsPlainInteger(instruction) || instruction.Opcode != 0x8d || !instruction.HasModrm || !instruction.RipRelative) return false;
    register_ = instruction.RegisterOperand();
    target = instruction.RipTarget;
    return true;
}

[[nodiscard]] inline bool IsRipMove(const Instruction& instruction, bool& load, unsigned& register_, std::uint64_t& target) {
    if (!IsPlainInteger(instruction) || !instruction.Wide || !instruction.HasModrm || !instruction.RipRelative) return false;
    if (instruction.Opcode != 0x8b && instruction.Opcode != 0x89) return false;
    load = instruction.Opcode == 0x8b;
    register_ = instruction.RegisterOperand();
    target = instruction.RipTarget;
    return true;
}

[[nodiscard]] inline bool IsRegAdd(const Instruction& instruction, unsigned& destination, unsigned& source) {
    if (!IsPlainInteger(instruction) || !instruction.Wide || !instruction.HasModrm || instruction.Mod != 3) return false;
    if (instruction.Opcode != 0x01 && instruction.Opcode != 0x03) return false;
    if (instruction.Opcode == 0x01) { destination = instruction.RmOperand(); source = instruction.RegisterOperand(); }
    else { destination = instruction.RegisterOperand(); source = instruction.RmOperand(); }
    return true;
}

[[nodiscard]] inline bool IsDirectBranch(const Instruction& instruction, bool& call, std::int64_t& displacement) {
    if (!IsPlainInteger(instruction) || (instruction.Opcode != 0xe8 && instruction.Opcode != 0xe9) || instruction.Length != 5) return false;
    call = instruction.Opcode == 0xe8;
    displacement = static_cast<std::int32_t>(instruction.Immediate);
    return true;
}

[[nodiscard]] inline bool IsIndirectBranch(const Instruction& instruction, bool& call) {
    if (!IsPlainInteger(instruction) || instruction.Opcode != 0xff || !instruction.HasModrm) return false;
    if (instruction.Reg == 2) call = true;
    else if (instruction.Reg == 4) call = false;
    else return false;
    return true;
}

[[nodiscard]] inline bool IsReturn(const Instruction& instruction) {
    if (!IsPlainInteger(instruction)) return false;
    return instruction.Opcode == 0xc3 || instruction.Opcode == 0xc2 || instruction.Opcode == 0xcb || instruction.Opcode == 0xca;
}

enum class TrackedKind : std::uint8_t { Unknown, Immediate, Global };

struct TrackedValue {
    TrackedKind Kind = TrackedKind::Unknown;
    std::uint64_t Value = 0;
    std::uint64_t Source = 0;
    [[nodiscard]] bool Known() const { return Kind != TrackedKind::Unknown; }
};

[[nodiscard]] std::string HexAddress(std::uint64_t value);

constexpr unsigned kRegisterRax = 0;
constexpr unsigned kRegisterRsi = 6;
constexpr unsigned kRegisterRdi = 7;

inline constexpr std::array<unsigned, 9> kVolatileRegisters{0, 1, 2, 6, 7, 8, 9, 10, 11};

class ConstantTracker {
public:
    void Reset();
    void Step(const Instruction& instruction);
    [[nodiscard]] const std::array<TrackedValue, 16>& Registers() const { return registers; }

private:
    std::array<TrackedValue, 16> registers;
};

class X64Image {
public:
    explicit X64Image(std::span<const std::uint8_t> bytes);

    [[nodiscard]] bool IsX64Elf() const { return x64Elf; }
    [[nodiscard]] const std::vector<ImageSegment>& Segments() const { return segments; }
    [[nodiscard]] bool IsExecutableAddress(std::uint64_t address) const;
    [[nodiscard]] std::optional<std::uint64_t> OffsetOf(std::uint64_t address) const;
    [[nodiscard]] std::optional<std::uint64_t> AddressOf(std::uint64_t offset) const;
    [[nodiscard]] std::span<const std::uint8_t> Bytes(std::uint64_t address, std::uint64_t size) const;
    [[nodiscard]] std::optional<std::uint64_t> Read(std::uint64_t address, unsigned size) const;
    std::vector<std::uint64_t> FindBytes(std::span<const std::uint8_t> pattern, int executable) const;

    [[nodiscard]] const std::vector<Relocation>& Relocations() const;
    [[nodiscard]] std::vector<Relocation> RelocationsAt(std::uint64_t address) const;
    std::vector<std::uint64_t> RelocationOffsetsWithAddend(std::uint64_t addend) const;
    [[nodiscard]] std::optional<std::uint64_t> Value(std::uint64_t address) const;

    [[nodiscard]] bool InRelocationTable(std::uint64_t address, std::uint64_t size = 8) const;

    [[nodiscard]] const std::vector<RipReference>& LeaReferences() const;
    std::vector<std::uint64_t> RipReferencesTo(std::uint64_t target) const;
    [[nodiscard]] const std::vector<Branch>& DirectBranches() const;
    std::vector<Branch> BranchesTo(std::uint64_t target) const;
    [[nodiscard]] const std::vector<std::uint64_t>& FunctionStarts() const;
    [[nodiscard]] bool HasFunctionRanges() const;
    [[nodiscard]] const std::vector<CodeRange>& FunctionRanges() const;
    [[nodiscard]] std::optional<CodeRange> FunctionContaining(std::uint64_t address) const;

    [[nodiscard]] const std::vector<PltStub>& PltStubs() const;
    [[nodiscard]] std::optional<std::string_view> SymbolName(std::uint32_t index) const;

    [[nodiscard]] bool Decode(std::uint64_t address, Instruction& instruction) const;
    [[nodiscard]] static bool DecodeBytes(std::span<const std::uint8_t> bytes, std::uint64_t address, Instruction& instruction);

private:
    std::span<const std::uint8_t> bytes;
    bool x64Elf = false;
    std::vector<ImageSegment> segments;
    std::uint64_t symbolTable = 0;
    std::uint64_t symbolEntrySize = 24;
    std::uint64_t stringTable = 0;
    std::uint64_t stringTableSize = 0;
    std::uint64_t relativeRelocations = 0;
    std::uint64_t relativeRelocationsSize = 0;
    std::uint64_t pltRelocations = 0;
    std::uint64_t pltRelocationsSize = 0;

    mutable bool relocationsLoaded = false;
    mutable std::vector<Relocation> relocations;
    mutable bool pltRelocationsLoaded = false;
    mutable std::vector<Relocation> pltRelocationTable;
    mutable bool leaLoaded = false;
    mutable std::vector<RipReference> leaReferences;
    mutable bool branchesLoaded = false;
    mutable std::vector<Branch> directBranches;
    mutable bool functionStartsLoaded = false;
    mutable std::vector<std::uint64_t> functionStarts;
    mutable bool functionRangesLoaded = false;
    mutable std::vector<CodeRange> functionRanges;
    mutable bool pltLoaded = false;
    mutable std::vector<PltStub> pltStubs;

    void parse();
    void loadRelocations(bool plt) const;
    void loadLeaReferences() const;
    void loadDirectBranches() const;
    void loadFunctionStarts() const;
    void loadFunctionRanges() const;
    void loadPltStubs() const;
    [[nodiscard]] std::uint64_t readU64(std::size_t offset) const;
    [[nodiscard]] std::uint32_t readU32(std::size_t offset) const;
    [[nodiscard]] std::uint16_t readU16(std::size_t offset) const;
    [[nodiscard]] std::optional<std::uint64_t> fileOffsetOf(std::uint64_t address) const;
    [[nodiscard]] std::uint64_t executableEnd(std::uint64_t address) const;
};

}
#endif
