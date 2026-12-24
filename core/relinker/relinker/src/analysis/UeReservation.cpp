#include <relinker/analysis/UeReservation.hpp>
#include <nid/NidCompute.hpp>
#include <algorithm>
#include <map>
#include <set>

namespace Relinker::Analysis {

namespace {

constexpr std::array<std::string_view, 2> kReserveImports{"sceKernelReserveVirtualRange", "mmap"};
constexpr unsigned kSearchInstructions = 24;
constexpr unsigned kSpanInstructions = 6;
constexpr std::uint64_t kAddressSpan = 128;

struct ReserveTargets {
    std::map<std::uint64_t, std::string> Stubs;
    std::map<std::uint64_t, std::string> Slots;
};

ReserveTargets FindReserveTargets(const X64Image& image) {
    ReserveTargets targets;
    for (const auto& stub : image.PltStubs()) {
        const std::string_view nid = std::string_view(stub.Name).substr(0, stub.Name.find('#'));
        for (const auto name : kReserveImports) {
            if (nid != Nid::ComputeNid(std::string(name), "")) continue;
            targets.Stubs[stub.Address] = std::string(name);
            targets.Slots[stub.GotSlot] = std::string(name);
        }
    }
    return targets;
}

ReservationResult Stop(const ChainStatus status, const std::string& step, const std::string& reason) {
    ReservationResult result;
    result.Status = status;
    result.Step = step;
    result.Reason = reason;
    return result;
}

ReservationResult Stop(const ChainStatus status, const std::string& step, const std::string& reason, std::vector<WindowSite> windows) {
    ReservationResult result = Stop(status, step, reason);
    result.Windows = std::move(windows);
    return result;
}

struct Candidate {
    std::string Import;
    std::optional<std::uint64_t> Length;
    std::uint64_t LengthOperand = 0;
    CodeRange Function;
};

struct MemoryReference {
    std::uint64_t Target = 0;
    std::uint64_t Span = 0;
};

}

ReservationResult FindReservation(const X64Image& image, const std::vector<ConstructorCall>& calls) {
    if (!image.IsX64Elf()) return Stop(ChainStatus::NotFound, "image", "not an x86-64 ELF");
    const auto targets = FindReserveTargets(image);
    if (targets.Stubs.empty()) return Stop(ChainStatus::NotFound, "reservation", "the image imports no reservation function");
    std::map<std::uint64_t, Candidate> candidates;
    for (const auto& call : calls) {
        ConstantTracker tracker;
        tracker.Reset();
        std::uint64_t current = call.Function.Begin;
        while (current < call.Site && current < call.Function.End) {
            Instruction instruction;
            if (!image.Decode(current, instruction)) return Stop(ChainStatus::Rejected, "reservation", "the constructor caller at " + HexAddress(call.Function.Begin) + " does not decode at " + HexAddress(current));
            const auto* import = static_cast<const std::string*>(nullptr);
            if (instruction.Map == 1 && !instruction.Vex && instruction.Opcode == 0xe8 && instruction.Length == 5) {
                const auto found = targets.Stubs.find(instruction.Next() + static_cast<std::int64_t>(static_cast<std::int32_t>(instruction.Immediate)));
                if (found != targets.Stubs.end()) import = &found->second;
            } else if (instruction.Map == 1 && !instruction.Vex && instruction.Opcode == 0xff && instruction.HasModrm && instruction.Reg == 2 && instruction.RipRelative) {
                const auto found = targets.Slots.find(instruction.RipTarget);
                if (found != targets.Slots.end()) import = &found->second;
            }
            if (import) {
                Candidate candidate;
                candidate.Import = *import;
                candidate.Function = call.Function;
                const auto& length = tracker.Registers()[kRegisterRsi];
                if (length.Kind == TrackedKind::Immediate) {
                    candidate.Length = length.Value;
                    candidate.LengthOperand = length.Source;
                }
                candidates.emplace(current, candidate);
            }
            tracker.Step(instruction);
            current = instruction.Next();
        }
    }
    if (candidates.empty()) return Stop(ChainStatus::NotFound, "reservation", "no reservation call before the constructor call");
    if (candidates.size() > 1) return Stop(ChainStatus::Rejected, "reservation", "several reservation calls before the constructor call: " + HexAddress(candidates.begin()->first) + ", " + HexAddress(candidates.rbegin()->first));
    const auto& [site, candidate] = *candidates.begin();
    if (!candidate.Length) return Stop(ChainStatus::Rejected, "reservation", "the reservation length at " + HexAddress(site) + " is not an immediate");

    std::optional<std::uint64_t> window;
    std::optional<unsigned> windowRegister;
    std::optional<unsigned> sumRegister;
    std::optional<unsigned> baseRegister;
    std::optional<std::uint64_t> baseGlobal;
    std::optional<std::uint64_t> endGlobal;
    std::vector<Instruction> following;
    std::uint64_t current = site + 5;
    for (unsigned count = 0; count < kSearchInstructions && current < candidate.Function.End; ++count) {
        Instruction instruction;
        if (!image.Decode(current, instruction)) return Stop(ChainStatus::Rejected, "reservation", "the code after the reservation call does not decode at " + HexAddress(current));
        following.push_back(instruction);
        unsigned destination = 0;
        unsigned source = 0;
        std::uint64_t value = 0;
        bool load = false;
        std::uint64_t target = 0;
        if (IsMovabs(instruction, destination, value) && value != 0 && value != *candidate.Length && !window) {
            window = value;
            windowRegister = destination;
        } else if (window && !sumRegister && IsRegAdd(instruction, destination, source)) {
            if (destination == *windowRegister) { sumRegister = destination; baseRegister = source; }
            else if (source == *windowRegister) { sumRegister = destination; baseRegister = destination; }
        } else if (sumRegister && !endGlobal && IsRipMove(instruction, load, destination, target) && !load && destination == *sumRegister) {
            endGlobal = target;
        }
        current = instruction.Next();
    }
    if (!window) return Stop(ChainStatus::Rejected, "reservation", "no window constant after the reservation call at " + HexAddress(site));
    const std::uint64_t length = *candidate.Length;
    const std::uint64_t gap = length - *window;
    if (*window >= length || gap == 0 || gap > length / 2) return Stop(ChainStatus::Rejected, "reservation", "the window " + HexAddress(*window) + " does not fit the reservation " + HexAddress(length));
    if (!sumRegister || !endGlobal) return Stop(ChainStatus::Rejected, "reservation", "the window constant is not added to the reserved base after the reservation call");
    const auto add = std::find_if(following.begin(), following.end(), [&](const Instruction& instruction) {
        unsigned destination = 0;
        unsigned source = 0;
        if (!IsRegAdd(instruction, destination, source)) return false;
        return destination == *sumRegister && (destination == *windowRegister || source == *windowRegister);
    });
    if (add != following.end()) {
        for (auto it = std::max(following.begin(), add - static_cast<std::ptrdiff_t>(kSpanInstructions)); it != add; ++it) {
            bool load = false;
            unsigned destination = 0;
            std::uint64_t target = 0;
            if (IsRipMove(*it, load, destination, target) && !load && destination == *baseRegister) baseGlobal = target;
        }
    }

    Reservation reservation;
    reservation.Length = length;
    reservation.LengthOperand = candidate.LengthOperand;
    reservation.Window = *window;
    reservation.BaseGlobal = baseGlobal.value_or(0);
    reservation.EndGlobal = *endGlobal;
    reservation.CallSite = site;
    reservation.Import = candidate.Import;
    reservation.Function = candidate.Function;

    std::vector<std::uint8_t> pattern(8);
    for (unsigned index = 0; index < 8; ++index) pattern[index] = static_cast<std::uint8_t>(reservation.Window >> (8 * index));
    std::vector<std::uint64_t> offsets = image.FindBytes(pattern, -1);
    if (offsets.empty()) return Stop(ChainStatus::Rejected, "window", "the window constant is not in the image", std::vector<WindowSite>{});

    std::set<std::uint64_t> accepted;
    accepted.insert(reservation.Function.Begin);
    for (const auto& call : calls) accepted.insert(call.Function.Begin);
    if (reservation.BaseGlobal) {
        for (const auto reference : image.RipReferencesTo(reservation.BaseGlobal)) {
            if (const auto range = image.FunctionContaining(reference)) accepted.insert(range->Begin);
        }
    }
    std::vector<MemoryReference> references;
    for (const auto begin : accepted) {
        const auto range = image.FunctionContaining(begin);
        if (!range || range->Begin != begin) continue;
        std::uint64_t current = range->Begin;
        for (unsigned count = 0; current < range->End; ++count) {
            Instruction instruction;
            if (!image.Decode(current, instruction)) return Stop(ChainStatus::Rejected, "window", "the platform memory function at " + HexAddress(begin) + " does not decode at " + HexAddress(current));
            if (instruction.RipRelative) {
                unsigned register_ = 0;
                std::uint64_t target = 0;
                references.push_back({instruction.RipTarget, IsLeaRip(instruction, register_, target) ? kAddressSpan : std::max<std::uint64_t>(instruction.MemoryOperandSize, 8)});
            }
            current = instruction.Next();
        }
    }

    std::vector<WindowSite> sites;
    for (const auto offset : offsets) {
        const auto address = image.AddressOf(offset);
        if (!address || image.InRelocationTable(*address)) continue;
        WindowSite entry;
        entry.Address = *address;
        entry.InCode = image.IsExecutableAddress(*address);
        if (entry.InCode) {
            const auto range = image.FunctionContaining(*address);
            const bool inside = range && accepted.count(range->Begin) != 0;
            const auto prefix = image.Read(*address - 2, 2);
            const bool immediate = prefix && (*prefix & 0xff) >= 0x48 && (*prefix & 0xff) <= 0x4f && ((*prefix >> 8) & 0xff) >= 0xb8 && ((*prefix >> 8) & 0xff) <= 0xbf;
            if (inside) {
                if (!immediate) return Stop(ChainStatus::Rejected, "window", "the window constant at " + HexAddress(*address) + " is not a movabs immediate", std::move(sites));
                entry.Accepted = true;
                entry.Reason = "inside a platform memory function";
            } else {
                entry.Reason = "outside the platform memory functions";
            }
        } else {
            for (const auto& reference : references) {
                if (reference.Target <= *address && *address + 8 <= reference.Target + reference.Span) {
                    entry.Accepted = true;
                    entry.Reason = "referenced by a platform memory function";
                    break;
                }
            }
            if (!entry.Accepted) entry.Reason = "not referenced by the platform memory functions";
        }
        sites.push_back(entry);
    }
    std::sort(sites.begin(), sites.end(), [](const WindowSite& left, const WindowSite& right) { return left.Address < right.Address; });
    ReservationResult result;
    result.Status = ChainStatus::Found;
    result.Found = reservation;
    result.Windows = std::move(sites);
    return result;
}

std::optional<ReservationPlan> PlanReservation(const Reservation& reservation, const std::uint64_t reserveCap) {
    if (reserveCap == 0 || reservation.Window >= reservation.Length) return std::nullopt;
    const std::uint64_t gap = reservation.Length - reservation.Window;
    const std::uint64_t length = std::min(reservation.Length, reserveCap);
    if (length <= gap) return std::nullopt;
    return ReservationPlan{length, length - gap};
}

}
