#ifndef RELINKER_ANALYSIS_UERESERVATION_HPP
#define RELINKER_ANALYSIS_UERESERVATION_HPP

#include <relinker/analysis/UeBinned3Finder.hpp>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Relinker::Analysis {

struct Reservation {
    std::uint64_t Length = 0;
    std::uint64_t LengthOperand = 0;
    std::uint64_t Window = 0;
    std::uint64_t BaseGlobal = 0;
    std::uint64_t EndGlobal = 0;
    std::uint64_t CallSite = 0;
    std::string Import;
    CodeRange Function;
};

struct WindowSite {
    std::uint64_t Address = 0;
    bool InCode = false;
    bool Accepted = false;
    std::string Reason;
};

struct ReservationResult {
    ChainStatus Status = ChainStatus::NotFound;
    std::string Step;
    std::string Reason;
    std::optional<Reservation> Found;
    std::vector<WindowSite> Windows;
};

ReservationResult FindReservation(const X64Image& image, const std::vector<ConstructorCall>& calls);

struct ReservationPlan {
    std::uint64_t Length = 0;
    std::uint64_t Window = 0;
};

[[nodiscard]] std::optional<ReservationPlan> PlanReservation(const Reservation& reservation, std::uint64_t reserveCap);

}
#endif
