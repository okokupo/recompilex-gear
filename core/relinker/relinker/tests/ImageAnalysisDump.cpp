#include <relinker/analysis/UeBinned3Finder.hpp>
#include <relinker/analysis/UeReservation.hpp>
#include <relinker/analysis/X64ImageAnalysis.hpp>
#include <relinker/patching/EnginePatch.hpp>
#include <algorithm>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

namespace {

std::optional<std::uint64_t> Parse(const std::string& text) {
    std::uint64_t value = 0;
    const bool hexadecimal = text.starts_with("0x") || text.starts_with("0X");
    const auto* begin = text.data() + (hexadecimal ? 2 : 0);
    const auto parsed = std::from_chars(begin, text.data() + text.size(), value, hexadecimal ? 16 : 10);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size()) return std::nullopt;
    return value;
}

void Hex(const std::uint64_t value) {
    std::cout << "0x" << std::hex << value << std::dec;
}

int HexDigit(const char character) {
    if (character >= '0' && character <= '9') return character - '0';
    if (character >= 'a' && character <= 'f') return character - 'a' + 10;
    if (character >= 'A' && character <= 'F') return character - 'A' + 10;
    return -1;
}

void Dump(const Relinker::Analysis::Instruction& instruction) {
    std::cout << "ins";
    Hex(instruction.Address);
    std::cout << " len=" << instruction.Length << " map=" << static_cast<unsigned>(instruction.Map) << " opcode=" << std::hex << static_cast<unsigned>(instruction.Opcode) << std::dec
              << " wide=" << instruction.Wide << " vex=" << instruction.Vex << " modrm=" << instruction.HasModrm;
    if (instruction.HasModrm) std::cout << " mod=" << static_cast<unsigned>(instruction.Mod) << " reg=" << static_cast<unsigned>(instruction.Reg) << " rm=" << static_cast<unsigned>(instruction.Rm);
    if (instruction.RipRelative) {
        std::cout << " rip=";
        Hex(instruction.RipTarget);
        std::cout << " access=" << instruction.MemoryOperandSize;
    }
    if (instruction.HasImmediate) {
        std::cout << " imm=";
        Hex(instruction.Immediate);
        std::cout << " immsize=" << instruction.ImmediateSize;
    }
    std::cout << "\n";
}

}

int main(int argc, char* argv[]) {
    if (argc < 3) {
        std::cerr << "usage: image_analysis_dump <elf> <command> [arguments]\n";
        return 2;
    }
    std::ifstream file(argv[1], std::ios::binary);
    const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    const Relinker::Analysis::X64Image image(bytes);
    const std::string command = argv[2];
    const auto argument = [&](int index) { return argc > index ? Parse(argv[index]) : std::nullopt; };
    if (command == "valid") {
        std::cout << (image.IsX64Elf() ? "x64" : "none") << "\n";
    } else if (command == "segments") {
        for (const auto& segment : image.Segments()) {
            std::cout << "segment";
            Hex(segment.Address);
            std::cout << " offset=";
            Hex(segment.Offset);
            std::cout << " size=";
            Hex(segment.FileSize);
            std::cout << " mem=";
            Hex(segment.MemorySize);
            std::cout << " flags=" << segment.Flags << "\n";
        }
    } else if (command == "value" && argc > 3) {
        if (const auto value = image.Value(*argument(3))) { Hex(*value); std::cout << "\n"; }
        else std::cout << "none\n";
    } else if (command == "relocs-at" && argc > 3) {
        for (const auto& relocation : image.RelocationsAt(*argument(3))) {
            std::cout << "reloc type=" << relocation.Type << " symbol=" << relocation.Symbol << " addend=";
            Hex(static_cast<std::uint64_t>(relocation.Addend));
            std::cout << "\n";
        }
    } else if (command == "reloc-addend" && argc > 3) {
        for (const auto offset : image.RelocationOffsetsWithAddend(*argument(3))) { Hex(offset); std::cout << "\n"; }
    } else if (command == "lea-to" && argc > 3) {
        for (const auto& reference : image.LeaReferences())
            if (reference.Target == *argument(3)) {
                std::cout << "lea site=";
                Hex(reference.Site);
                std::cout << " reg=" << reference.Register << " wide=" << reference.Wide << " target=";
                Hex(reference.Target);
                std::cout << "\n";
            }
    } else if (command == "riprefs" && argc > 3) {
        for (const auto site : image.RipReferencesTo(*argument(3))) { Hex(site); std::cout << "\n"; }
    } else if (command == "branches-to" && argc > 3) {
        for (const auto& branch : image.BranchesTo(*argument(3))) {
            std::cout << (branch.Call ? "call " : "jmp ");
            Hex(branch.Site);
            std::cout << "\n";
        }
    } else if (command == "start" && argc > 3) {
        const auto& starts = image.FunctionStarts();
        const auto it = std::upper_bound(starts.begin(), starts.end(), *argument(3));
        if (it == starts.begin()) std::cout << "none\n";
        else { Hex(*(it - 1)); std::cout << "\n"; }
    } else if (command == "starts-count") {
        std::cout << image.FunctionStarts().size() << "\n";
    } else if (command == "function" && argc > 3) {
        if (const auto range = image.FunctionContaining(*argument(3))) {
            std::cout << "range ";
            Hex(range->Begin);
            std::cout << " end=";
            Hex(range->End);
            std::cout << "\n";
        } else std::cout << "none\n";
    } else if (command == "ranges-count") {
        std::cout << (image.HasFunctionRanges() ? "" : "fallback ") << image.FunctionRanges().size() << "\n";
    } else if (command == "plt") {
        for (const auto& stub : image.PltStubs()) {
            std::cout << "plt ";
            Hex(stub.Address);
            std::cout << " got=";
            Hex(stub.GotSlot);
            std::cout << " symbol=" << (stub.Symbol ? std::to_string(*stub.Symbol) : std::string("none")) << " name=" << stub.Name << "\n";
        }
    } else if (command == "decode" && argc > 3) {
        std::uint64_t address = *argument(3);
        const std::uint64_t count = argument(4).value_or(1);
        for (std::uint64_t index = 0; index < count; ++index) {
            Relinker::Analysis::Instruction instruction;
            if (!image.Decode(address, instruction)) {
                std::cout << "decode-fail ";
                Hex(address);
                std::cout << "\n";
                break;
            }
            Dump(instruction);
            address = instruction.Next();
        }
    } else if (command == "find" && argc > 3) {
        const std::string text = argv[3];
        std::vector<std::uint8_t> pattern;
        if (text.size() % 2 != 0) return 2;
        for (std::size_t index = 0; index < text.size(); index += 2) {
            const int high = HexDigit(text[index]);
            const int low = HexDigit(text[index + 1]);
            if (high < 0 || low < 0) return 2;
            pattern.push_back(static_cast<std::uint8_t>(high * 16 + low));
        }
        const int executable = argc > 4 ? (argv[4][0] == 'x' ? 1 : 0) : -1;
        for (const auto offset : image.FindBytes(pattern, executable)) { Hex(offset); std::cout << "\n"; }
    } else if (command == "binned3") {
        const auto result = Relinker::Analysis::FindAllocatorChain(image, argc > 3 ? argv[3] : "Binned3");
        const char* status = result.Status == Relinker::Analysis::ChainStatus::Found ? "found" : result.Status == Relinker::Analysis::ChainStatus::Rejected ? "rejected" : "notfound";
        std::cout << "status " << status << " step=" << result.Step << " reason=" << result.Reason << "\n";
        if (!result.Chain) return 0;
        const auto& chain = *result.Chain;
        std::cout << "name ";
        Hex(chain.Name);
        std::cout << " wide=" << chain.WideName << "\n";
        std::cout << "getter ";
        Hex(chain.Getter);
        std::cout << "\nvtable ";
        Hex(chain.Vtable);
        std::cout << " slots=" << chain.SlotCount << " nameslot=" << chain.NameSlot << " nextheader=" << chain.NextTableHeaderZero << " layout=" << Relinker::Analysis::LayoutKey(chain).value_or(999) << "\n";
        std::cout << "constructor ";
        Hex(chain.Constructor);
        std::cout << "\n";
        for (const auto& call : chain.Calls) {
            std::cout << "call ";
            Hex(call.Site);
            std::cout << " function=";
            Hex(call.Function.Begin);
            std::cout << " object=";
            if (call.Object) Hex(*call.Object);
            else std::cout << "none";
            std::cout << "\n";
        }
    } else if (command == "reservation" && argc > 3) {
        const auto chain = Relinker::Analysis::FindAllocatorChain(image, argv[3]);
        if (!chain.Chain) {
            std::cout << "status nochain step=" << chain.Step << " reason=" << chain.Reason << "\n";
            return 0;
        }
        const auto result = Relinker::Analysis::FindReservation(image, chain.Chain->Calls);
        const char* status = result.Status == Relinker::Analysis::ChainStatus::Found ? "found" : result.Status == Relinker::Analysis::ChainStatus::Rejected ? "rejected" : "notfound";
        std::cout << "status " << status << " step=" << result.Step << " reason=" << result.Reason << "\n";
        if (result.Found && argc > 4) {
            if (const auto plan = Relinker::Analysis::PlanReservation(*result.Found, *Parse(argv[4]))) {
                std::cout << "plan length=";
                Hex(plan->Length);
                std::cout << " window=";
                Hex(plan->Window);
                std::cout << "\n";
            } else std::cout << "plan none\n";
        }
        if (result.Found) {
            const auto& reservation = *result.Found;
            std::cout << "reservation length=";
            Hex(reservation.Length);
            std::cout << " operand=";
            Hex(reservation.LengthOperand);
            std::cout << " window=";
            Hex(reservation.Window);
            std::cout << " base=";
            Hex(reservation.BaseGlobal);
            std::cout << " end=";
            Hex(reservation.EndGlobal);
            std::cout << " site=";
            Hex(reservation.CallSite);
            std::cout << " import=" << reservation.Import << " function=";
            Hex(reservation.Function.Begin);
            std::cout << "\n";
        }
        for (const auto& site : result.Windows) {
            std::cout << "window ";
            Hex(site.Address);
            std::cout << " code=" << site.InCode << " accepted=" << site.Accepted << " " << site.Reason << "\n";
        }
    } else if (command == "engine-patches") {
        Relinker::EnginePatch::Options options;
        if (const auto install = argument(3)) options.InstallAddress = *install;
        else options.InstallAddress = Relinker::EnginePatch::HostInstallAddress();
        if (const auto cap = argument(4)) options.ReserveCap = *cap;
        const auto report = Relinker::EnginePatch::Generate(image, options);
        std::cout << "entries " << report.Entries.size() << " step=" << report.Step << " reason=" << report.Reason << "\n";
        for (const auto& entry : report.Entries) {
            std::cout << "entry " << entry.Name << " va=";
            Hex(entry.VirtualAddress);
            std::cout << " expected=" << Relinker::GamePatch::Hex(entry.Expected) << " value=" << Relinker::GamePatch::Hex(entry.Value) << " description=" << entry.Description << "\n";
        }
        std::cout << "install ";
        Hex(Relinker::EnginePatch::HostInstallAddress());
        std::cout << "\n";
    } else {
        std::cerr << "unknown command\n";
        return 2;
    }
    return 0;
}
