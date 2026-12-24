#ifndef RELINKER_ANALYSIS_UEBINNED3FINDER_HPP
#define RELINKER_ANALYSIS_UEBINNED3FINDER_HPP

#include <relinker/analysis/X64ImageAnalysis.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Relinker::Analysis {

struct ConstructorCall {
    std::uint64_t Site = 0;
    CodeRange Function;
    std::optional<std::uint64_t> Object;
};

struct AllocatorChain {
    std::uint64_t Name = 0;
    bool WideName = false;
    std::uint64_t Getter = 0;
    std::uint64_t Vtable = 0;
    unsigned SlotCount = 0;
    unsigned NameSlot = 0;
    bool NextTableHeaderZero = false;
    std::uint64_t Constructor = 0;
    std::vector<ConstructorCall> Calls;
};

enum class ChainStatus { NotFound, Rejected, Found };

struct ChainResult {
    ChainStatus Status = ChainStatus::NotFound;
    std::string Step;
    std::string Reason;
    std::optional<AllocatorChain> Chain;
};

ChainResult FindAllocatorChain(const X64Image& image, std::string_view name);

[[nodiscard]] std::optional<unsigned> LayoutKey(const AllocatorChain& chain);

}
#endif
