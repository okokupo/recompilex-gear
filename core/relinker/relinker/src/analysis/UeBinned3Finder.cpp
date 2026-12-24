#include <relinker/analysis/UeBinned3Finder.hpp>
#include <algorithm>
#include <array>
#include <cstring>
#include <iterator>
#include <set>
#include "prx/libkernel/UeAllocator/include/UeSlotLayouts.hpp"

namespace Relinker::Analysis {

namespace {

constexpr std::uint64_t kMaximumVtableSlots = 256;
constexpr std::uint64_t kGetterLeaLimit = 64;

ChainResult Stop(const ChainStatus status, const std::string& step, const std::string& reason) {
    return {status, step, reason, std::nullopt};
}

std::optional<std::uint64_t> FunctionStartOf(const X64Image& image, const std::uint64_t address) {
    const auto& starts = image.FunctionStarts();
    const auto it = std::upper_bound(starts.begin(), starts.end(), address);
    if (it == starts.begin()) return std::nullopt;
    return *(it - 1);
}

std::vector<std::uint8_t> Wide(const std::string_view name) {
    std::vector<std::uint8_t> pattern;
    for (const char character : name) {
        pattern.push_back(static_cast<std::uint8_t>(character));
        pattern.push_back(0);
    }
    pattern.insert(pattern.end(), {0, 0});
    return pattern;
}

std::vector<std::uint8_t> Narrow(const std::string_view name) {
    std::vector<std::uint8_t> pattern(name.begin(), name.end());
    pattern.push_back(0);
    return pattern;
}

std::optional<std::string> ReadNarrowString(const X64Image& image, const std::uint64_t address, const std::size_t limit) {
    const auto data = image.Bytes(address, limit);
    if (data.empty()) return std::nullopt;
    const auto* first = reinterpret_cast<const char*>(data.data());
    const void* terminator = std::memchr(first, 0, data.size());
    if (!terminator) return std::nullopt;
    return std::string(first, static_cast<std::size_t>(reinterpret_cast<const char*>(terminator) - first));
}

bool ReturnsWithin(const X64Image& image, const std::uint64_t address, const std::uint64_t limit) {
    std::uint64_t current = address;
    for (unsigned count = 0; count < 8 && current < limit; ++count) {
        Instruction instruction;
        if (!image.Decode(current, instruction)) return false;
        if (IsReturn(instruction)) return true;
        if (instruction.Opcode == 0xe8 || instruction.Opcode == 0xe9) return false;
        current = instruction.Next();
    }
    return false;
}

bool StoresThroughObject(const Instruction& instruction, const std::set<unsigned>& objects, const std::set<unsigned>& values) {
    if (instruction.Vex || instruction.Map != 1 || instruction.Opcode != 0x89 || !instruction.HasModrm || instruction.Mod != 0 || instruction.Rm == 4 || instruction.Rm == 5) return false;
    return values.count(instruction.RegisterOperand()) != 0 && objects.count(instruction.RmOperand()) != 0;
}

bool StoresVtablePointer(const X64Image& image, const std::uint64_t site, const std::uint64_t vtable, const std::uint64_t start, const CodeRange& range) {
    std::set<unsigned> objects{kRegisterRdi};
    std::set<unsigned> values;
    std::uint64_t current = start;
    bool reached = false;
    unsigned after = 0;
    for (unsigned count = 0; count < 16384 && current < range.End; ++count) {
        Instruction instruction;
        if (!image.Decode(current, instruction)) return false;
        unsigned destination = 0;
        unsigned source = 0;
        std::uint64_t target = 0;
        if (IsRegToRegMove(instruction, destination, source)) {
            if (objects.count(source)) objects.insert(destination);
            if (values.count(source)) values.insert(destination);
        } else if (IsLeaRip(instruction, destination, target) && target == vtable) {
            if (current == site) reached = true;
            values.insert(destination);
        } else if (StoresThroughObject(instruction, objects, values)) {
            return reached;
        } else if (IsReturn(instruction)) {
            return false;
        } else {
            bool call = false;
            if (IsIndirectBranch(instruction, call)) {
                for (const auto index : kVolatileRegisters) {
                    objects.erase(index);
                    values.erase(index);
                }
            } else if (instruction.Map == 1 && !instruction.Vex && instruction.Opcode == 0xe8) {
                for (const auto index : kVolatileRegisters) {
                    objects.erase(index);
                    values.erase(index);
                }
            } else if (instruction.Map == 1 && !instruction.Vex && instruction.Opcode == 0xe9) return false;
        }
        if (reached && ++after > 16) return false;
        current = instruction.Next();
    }
    return false;
}

bool HoldsFunction(const X64Image& image, const std::optional<std::uint64_t>& value) {
    return value && *value != 0 && image.IsExecutableAddress(*value);
}

}

ChainResult FindAllocatorChain(const X64Image& image, const std::string_view name) {
    if (!image.IsX64Elf()) return Stop(ChainStatus::NotFound, "image", "not an x86-64 ELF");
    std::vector<std::pair<std::uint64_t, bool>> names;
    for (const auto offset : image.FindBytes(Wide(name), 0)) {
        const auto address = image.AddressOf(offset);
        if (address && *address % 2 == 0 && image.Read(*address - 2, 2) == std::optional<std::uint64_t>(0)) names.emplace_back(*address, true);
    }
    for (const auto offset : image.FindBytes(Narrow(name), 0)) {
        const auto address = image.AddressOf(offset);
        if (address && image.Read(*address - 1, 1) == std::optional<std::uint64_t>(0)) names.emplace_back(*address, false);
    }
    if (names.empty()) return Stop(ChainStatus::NotFound, "name", "no allocator name string");
    if (names.size() > 1) return Stop(ChainStatus::Rejected, "name", "several allocator name strings: " + HexAddress(names.front().first) + ", " + HexAddress(names.back().first));

    std::vector<std::uint64_t> getters;
    for (const auto& reference : image.LeaReferences()) {
        if (reference.Target != names.front().first || reference.Register != 0) continue;
        Instruction instruction;
        if (!image.Decode(reference.Site, instruction) || instruction.Opcode != 0x8d || !instruction.RipRelative || instruction.RipTarget != names.front().first) continue;
        if (!ReturnsWithin(image, instruction.Next(), reference.Site + 16)) continue;
        const auto start = FunctionStartOf(image, reference.Site);
        if (start && reference.Site + instruction.Length <= *start + kGetterLeaLimit) getters.push_back(*start);
    }
    std::sort(getters.begin(), getters.end());
    getters.erase(std::unique(getters.begin(), getters.end()), getters.end());
    if (getters.empty()) return Stop(ChainStatus::Rejected, "getter", "no function returns the allocator name");
    if (getters.size() > 1) return Stop(ChainStatus::Rejected, "getter", "several functions return the allocator name: " + HexAddress(getters.front()) + ", " + HexAddress(getters.back()));
    const std::uint64_t getter = getters.front();

    const auto getterSlots = image.RelocationOffsetsWithAddend(getter);
    std::set<std::uint64_t> slots(getterSlots.begin(), getterSlots.end());
    std::vector<std::uint8_t> pointer(8);
    for (unsigned index = 0; index < 8; ++index) pointer[index] = static_cast<std::uint8_t>(getter >> (8 * index));
    for (const auto offset : image.FindBytes(pointer, 0)) {
        const auto address = image.AddressOf(offset);
        if (address && *address % 8 == 0 && !image.InRelocationTable(*address)) slots.insert(*address);
    }
    if (slots.empty()) return Stop(ChainStatus::Rejected, "slot", "the name getter is not in a vtable");
    if (slots.size() > 1) return Stop(ChainStatus::Rejected, "slot", "the name getter is in several vtables: " + HexAddress(*slots.begin()) + ", " + HexAddress(*slots.rbegin()));
    const std::uint64_t slot = *slots.begin();
    const auto slotValue = image.Value(slot);
    if (!slotValue || *slotValue != getter) return Stop(ChainStatus::Rejected, "slot", "the vtable slot does not hold the name getter");

    std::uint64_t begin = slot;
    while (begin >= 16) {
        if (!HoldsFunction(image, image.Value(begin - 8))) break;
        begin -= 8;
    }
    const auto offsetToTop = image.Value(begin - 16);
    if (!offsetToTop || *offsetToTop != 0) return Stop(ChainStatus::Rejected, "vtable", "the vtable offset to top is not zero");
    const auto typeinfo = image.Value(begin - 8);
    if (typeinfo && *typeinfo != 0) {
        const auto typeName = image.Value(*typeinfo + 8);
        const auto text = typeName ? ReadNarrowString(image, *typeName, 256) : std::nullopt;
        if (!text || text->size() < name.size() || text->compare(text->size() - name.size(), name.size(), name) != 0)
            return Stop(ChainStatus::Rejected, "vtable", "the vtable typeinfo does not name the allocator");
    }
    std::uint64_t end = slot + 8;
    while (true) {
        if (!HoldsFunction(image, image.Value(end))) break;
        end += 8;
    }
    const std::uint64_t slotCount = (end - begin) / 8;
    if (slotCount == 0 || slotCount > kMaximumVtableSlots) return Stop(ChainStatus::Rejected, "vtable", "the vtable has an implausible slot count");
    const auto following = image.Value(end);
    const auto followingSecond = image.Value(end + 8);
    const bool nextHeaderZero = following && *following == 0 && followingSecond && *followingSecond == 0;

    std::vector<std::uint64_t> constructors;
    for (const auto& reference : image.LeaReferences()) {
        if (reference.Target != begin) continue;
        Instruction instruction;
        unsigned register_ = 0;
        std::uint64_t target = 0;
        if (!image.Decode(reference.Site, instruction) || !IsLeaRip(instruction, register_, target) || target != begin) continue;
        const auto start = FunctionStartOf(image, reference.Site);
        const auto range = image.FunctionContaining(reference.Site);
        if (!start || !range) continue;
        if (StoresVtablePointer(image, reference.Site, begin, *start, *range)) constructors.push_back(*start);
    }
    const auto first = image.Value(begin);
    const auto second = image.Value(begin + 8);
    std::sort(constructors.begin(), constructors.end());
    constructors.erase(std::unique(constructors.begin(), constructors.end()), constructors.end());
    constructors.erase(std::remove_if(constructors.begin(), constructors.end(), [&](const std::uint64_t address) { return (first && *first == address) || (second && *second == address); }), constructors.end());
    if (constructors.empty()) return Stop(ChainStatus::Rejected, "constructor", "no function stores the vtable pointer into its object: the constructor is inlined");
    if (constructors.size() > 1) return Stop(ChainStatus::Rejected, "constructor", "several functions store the vtable pointer: " + HexAddress(constructors.front()) + ", " + HexAddress(constructors.back()));
    const std::uint64_t constructor = constructors.front();

    for (const auto& relocation : image.Relocations())
        if (relocation.Addend == static_cast<std::int64_t>(constructor)) return Stop(ChainStatus::Rejected, "calls", "the constructor address is taken by relocation at " + HexAddress(relocation.Offset));
    for (unsigned index = 0; index < 8; ++index) pointer[index] = static_cast<std::uint8_t>(constructor >> (8 * index));
    if (std::any_of(image.FindBytes(pointer, 0).begin(), image.FindBytes(pointer, 0).end(), [&](std::uint64_t offset) { const auto address = image.AddressOf(offset); return address && !image.InRelocationTable(*address); }))
        return Stop(ChainStatus::Rejected, "calls", "the constructor address is stored in data");
    const auto branches = image.BranchesTo(constructor);
    if (std::any_of(branches.begin(), branches.end(), [](const Branch& branch) { return !branch.Call; })) return Stop(ChainStatus::Rejected, "calls", "the constructor is tail-called");
    if (branches.empty()) return Stop(ChainStatus::Rejected, "calls", "the constructor has no direct call site");

    std::vector<ConstructorCall> calls;
    for (const auto& branch : branches) {
        const auto range = image.FunctionContaining(branch.Site);
        if (!range) return Stop(ChainStatus::Rejected, "calls", "the constructor call at " + HexAddress(branch.Site) + " is outside a function");
        ConstantTracker tracker;
        tracker.Reset();
        std::uint64_t current = range->Begin;
        while (current < branch.Site) {
            Instruction instruction;
            if (!image.Decode(current, instruction)) return Stop(ChainStatus::Rejected, "calls", "the caller of the constructor at " + HexAddress(current) + " does not decode");
            tracker.Step(instruction);
            current = instruction.Next();
        }
        if (current != branch.Site) return Stop(ChainStatus::Rejected, "calls", "the constructor call at " + HexAddress(branch.Site) + " is not on an instruction boundary");
        const auto& object = tracker.Registers()[kRegisterRdi];
        ConstructorCall call;
        call.Site = branch.Site;
        call.Function = *range;
        if (object.Kind == TrackedKind::Global) call.Object = object.Value;
        calls.push_back(call);
    }
    std::sort(calls.begin(), calls.end(), [](const ConstructorCall& left, const ConstructorCall& right) { return left.Site < right.Site; });

    AllocatorChain chain;
    chain.Name = names.front().first;
    chain.WideName = names.front().second;
    chain.Getter = getter;
    chain.Vtable = begin;
    chain.SlotCount = static_cast<unsigned>(slotCount);
    chain.NameSlot = static_cast<unsigned>((slot - begin) / 8);
    chain.NextTableHeaderZero = nextHeaderZero;
    chain.Constructor = constructor;
    chain.Calls = std::move(calls);
    return {ChainStatus::Found, {}, {}, chain};
}

std::optional<unsigned> LayoutKey(const AllocatorChain& chain) {
    const auto found = std::find_if(std::begin(UeSlotLayouts), std::end(UeSlotLayouts), [&](const UeSlotLayout& layout) { return layout.nameSlot == chain.NameSlot && layout.nslot == chain.SlotCount; });
    if (found == std::end(UeSlotLayouts)) return std::nullopt;
    return chain.NameSlot;
}

}
