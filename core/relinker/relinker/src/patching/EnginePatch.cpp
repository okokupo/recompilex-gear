#include <relinker/patching/EnginePatch.hpp>
#include <algorithm>
#include <cstring>
#include "prx/libkernel/UeAllocator/include/UeSlotLayouts.hpp"

namespace Relinker::EnginePatch {

namespace {

constexpr std::uint64_t kTrampolineLength = 22;
constexpr std::uint64_t kEntryLimit = 64;
constexpr std::uint64_t kGib = std::uint64_t{1} << 30;
constexpr char kInstallName[] = "ue_allocator_trampoline";
constexpr char kReservationName[] = "ue_reservation";
constexpr char kWindowName[] = "ue_window";

std::vector<std::uint8_t> LittleEndian(const std::uint64_t value, const unsigned size) {
    std::vector<std::uint8_t> bytes;
    for (unsigned index = 0; index < size; ++index) bytes.push_back(static_cast<std::uint8_t>(value >> (8 * index)));
    return bytes;
}

std::vector<std::uint8_t> BytesAt(const Analysis::X64Image& image, const std::uint64_t address, const std::uint64_t size) {
    const auto data = image.Bytes(address, size);
    return std::vector<std::uint8_t>(data.begin(), data.end());
}

std::string Size(const std::uint64_t value) {
    return value != 0 && value % kGib == 0 ? std::to_string(value / kGib) + " GiB" : Analysis::HexAddress(value);
}

Report Reject(const std::string& step, const std::string& reason) {
    Report report;
    report.Step = step;
    report.Reason = reason;
    return report;
}

}

std::vector<std::uint8_t> Trampoline(const std::uint32_t vtable, const std::uint32_t layoutKey, const std::uint64_t installAddress) {
    std::vector<std::uint8_t> bytes{0xbe};
    const auto table = LittleEndian(vtable, 4);
    bytes.insert(bytes.end(), table.begin(), table.end());
    bytes.push_back(0xba);
    const auto key = LittleEndian(layoutKey, 4);
    bytes.insert(bytes.end(), key.begin(), key.end());
    bytes.push_back(0x48);
    bytes.push_back(0xb8);
    const auto address = LittleEndian(installAddress, 8);
    bytes.insert(bytes.end(), address.begin(), address.end());
    bytes.push_back(0xff);
    bytes.push_back(0xe0);
    return bytes;
}

std::optional<std::uint64_t> EntryCoverage(const Analysis::X64Image& image, const std::uint64_t entry) {
    std::uint64_t offset = 0;
    while (offset < kTrampolineLength) {
        Analysis::Instruction instruction;
        if (!image.Decode(entry + offset, instruction)) return std::nullopt;
        offset += instruction.Length;
        if (offset > kEntryLimit) return std::nullopt;
    }
    return offset;
}

std::uint64_t HostInstallAddress() {
    return kUeInstallAddress;
}

Report Generate(const Analysis::X64Image& image, const Options& options) {
    if (!image.IsX64Elf() || options.ReserveCap == 0) return {};
    const auto chain = Analysis::FindAllocatorChain(image, UeAllocatorNarrowName);
    if (chain.Status == Analysis::ChainStatus::NotFound) return {};
    if (chain.Status != Analysis::ChainStatus::Found || !chain.Chain) return Reject(chain.Step, chain.Reason);
    const auto reservation = Analysis::FindReservation(image, chain.Chain->Calls);
    if (reservation.Status != Analysis::ChainStatus::Found || !reservation.Found) return Reject(reservation.Step, reservation.Reason);
    const auto layout = Analysis::LayoutKey(*chain.Chain);
    if (!layout) return Reject("layout", "slot layout " + std::to_string(chain.Chain->NameSlot) + "/" + std::to_string(chain.Chain->SlotCount) + " is not known");
    const auto plan = Analysis::PlanReservation(*reservation.Found, options.ReserveCap);
    if (!plan) return Reject("reservation", "the reserve cap " + Size(options.ReserveCap) + " leaves no window below the reservation");
    const std::uint64_t entry = chain.Chain->Constructor;
    const auto coverage = EntryCoverage(image, entry);
    if (!coverage) return Reject("trampoline", "the constructor entry does not decode");
    for (const auto& branch : image.DirectBranches())
        if (branch.Target > entry && branch.Target < entry + *coverage) return Reject("trampoline", "a branch enters the constructor prologue at " + Analysis::HexAddress(branch.Target));
    if (chain.Chain->Vtable > 0xffffffffull || options.ImageSlide > 0xffffffffull - chain.Chain->Vtable) return Reject("trampoline", "the vtable address does not fit the trampoline");
    const std::uint64_t vtable = chain.Chain->Vtable + options.ImageSlide;
    if (options.InstallAddress == 0) return Reject("trampoline", "no host install address");

    Report report;
    GamePatch::PatchEntry install;
    install.Name = kInstallName;
    install.VirtualAddress = entry;
    install.Expected = BytesAt(image, entry, *coverage);
    if (install.Expected.size() != *coverage) return Reject("trampoline", "the constructor entry is not in the file");
    install.Value = Trampoline(static_cast<std::uint32_t>(vtable), *layout, options.InstallAddress);
    if (install.Value.size() != kTrampolineLength || *coverage < kTrampolineLength) return Reject("trampoline", "the trampoline does not fit the constructor prologue");
    install.Value.resize(static_cast<std::size_t>(*coverage), 0x90);
    install.Description = "Unreal Engine allocator: constructor entry jumps to the host install (vtable " + Analysis::HexAddress(vtable) + ", layout " + std::to_string(*layout) + ")";
    report.Entries.push_back(std::move(install));

    if (plan->Length != reservation.Found->Length) {
        GamePatch::PatchEntry length;
        length.Name = kReservationName;
        length.VirtualAddress = reservation.Found->LengthOperand;
        length.Expected = BytesAt(image, length.VirtualAddress, 8);
        if (length.Expected != LittleEndian(reservation.Found->Length, 8)) return Reject("reservation", "the reservation operand at " + Analysis::HexAddress(length.VirtualAddress) + " does not hold the length");
        length.Value = LittleEndian(plan->Length, 8);
        length.Description = "Unreal Engine allocator: virtual reservation " + Size(reservation.Found->Length) + " -> " + Size(plan->Length);
        report.Entries.push_back(std::move(length));
    }
    unsigned index = 0;
    for (const auto& site : reservation.Windows) {
        if (!site.Accepted) continue;
        GamePatch::PatchEntry window;
        window.VirtualAddress = site.Address;
        window.Expected = BytesAt(image, site.Address, 8);
        if (window.Expected != LittleEndian(reservation.Found->Window, 8)) return Reject("window", "the window constant at " + Analysis::HexAddress(site.Address) + " is not in the file");
        ++index;
        if (plan->Window == reservation.Found->Window) continue;
        window.Name = kWindowName + std::to_string(index);
        window.Value = LittleEndian(plan->Window, 8);
        window.Description = "Unreal Engine allocator: memory window " + Size(reservation.Found->Window) + " -> " + Size(plan->Window) + (site.InCode ? "" : " (constant data)");
        report.Entries.push_back(std::move(window));
    }
    return report;
}

}
