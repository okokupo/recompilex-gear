#ifndef RELINKER_PATCHING_ENGINEPATCH_HPP
#define RELINKER_PATCHING_ENGINEPATCH_HPP

#include <relinker/analysis/UeReservation.hpp>
#include <relinker/patching/GamePatch.hpp>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Relinker::EnginePatch {

inline constexpr std::uint64_t kDefaultReserveCap = std::uint64_t{8} << 30;
inline constexpr std::uint64_t kUeInstallAddress = 0x0000700000000000;

struct Options {
    std::uint64_t ReserveCap = kDefaultReserveCap;
    std::uint64_t InstallAddress = 0;
    std::uint64_t ImageSlide = 0;
};

struct Report {
    std::vector<GamePatch::PatchEntry> Entries;
    std::string Step;
    std::string Reason;
};

[[nodiscard]] std::vector<std::uint8_t> Trampoline(std::uint32_t vtable, std::uint32_t layoutKey, std::uint64_t installAddress);
[[nodiscard]] std::optional<std::uint64_t> EntryCoverage(const Analysis::X64Image& image, std::uint64_t entry);

[[nodiscard]] std::uint64_t HostInstallAddress();

Report Generate(const Analysis::X64Image& image, const Options& options);

}
#endif
