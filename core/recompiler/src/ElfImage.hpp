#ifndef CORE_RECOMPILER_SRC_ELFIMAGE_HPP
#define CORE_RECOMPILER_SRC_ELFIMAGE_HPP

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace rx {

class ElfFileView;

struct ImageSymbol {
    std::string name;
    std::uint64_t address = 0;
    std::uint64_t size = 0;
};

struct ImageSegment {
    std::uint64_t address = 0;
    std::uint64_t size = 0;
    bool executable = false;
};

class ElfImage {
public:
    static ElfImage Load(const std::filesystem::path& path);

    std::span<const std::uint8_t> Bytes(std::uint64_t address, std::uint64_t size) const;
    bool IsExecutable(std::uint64_t address) const;
    const std::vector<ImageSymbol>& Functions() const { return functions_; }
    const std::vector<ImageSymbol>& UnwindFunctions() const { return unwind_; }
    const std::vector<ImageSegment>& Segments() const { return segments_; }
    std::pair<std::uint64_t, std::uint64_t> Relocations() const { return relocations_; }
    std::uint64_t FileBytes() const { return fileBytes_; }
    std::uint64_t MappedBytes() const { return mappedBytes_; }
    std::uint64_t MappedSpanBytes() const { return mappedSpanBytes_; }
    std::uint64_t ExecutableBytes() const { return executableBytes_; }
    std::optional<ImageSymbol> FunctionNamed(const std::string& name) const;

private:
    struct FileSegment {
        std::uint64_t address = 0;
        std::uint64_t size = 0;
        std::uint64_t offset = 0;
    };

    std::vector<ImageSymbol> UnwindFunctions(std::uint64_t header) const;

    std::uint64_t base_ = 0;
    std::uint64_t fileBytes_ = 0;
    std::uint64_t mappedBytes_ = 0;
    std::uint64_t mappedSpanBytes_ = 0;
    std::uint64_t executableBytes_ = 0;
    std::shared_ptr<ElfFileView> file_;
    std::vector<FileSegment> fileSegments_;
    std::vector<ImageSegment> segments_;
    std::vector<ImageSymbol> functions_;
    std::vector<ImageSymbol> unwind_;
    std::pair<std::uint64_t, std::uint64_t> relocations_{0, 0};
};

}

#endif
