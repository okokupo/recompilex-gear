#ifndef RX_IOS_TOOLCHAIN_HPP
#define RX_IOS_TOOLCHAIN_HPP

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace RxToolchain {

struct VirtualFile {
    std::string path;
    std::string contents;
};

struct Result {
    bool success = false;
    bool canRunAgain = true;
    std::string diagnostics;
};

inline constexpr const char* HeaderRoot = "/recompilex/include";
inline constexpr const char* GameTarget = "arm64-apple-ios18.0";

std::string CompilerVersion();
std::vector<VirtualFile> LoadHeaders(const std::filesystem::path& rxIncludeDirectory);
std::vector<std::string> GameCompileArguments(const std::filesystem::path& source, const std::filesystem::path& object,
                                              const std::filesystem::path& generatedDirectory);
std::vector<std::string> GameAssembleArguments(const std::filesystem::path& source, const std::filesystem::path& object,
                                               const std::filesystem::path& includeDirectory);
std::vector<std::string> GameLinkArguments(const std::vector<std::filesystem::path>& objects,
                                           const std::vector<std::filesystem::path>& inputs, const std::filesystem::path& output,
                                           const std::filesystem::path& metadata = {});
Result Compile(const std::vector<std::string>& arguments, const std::vector<VirtualFile>& files);
std::vector<Result> CompileAll(const std::vector<std::vector<std::string>>& commands, const std::vector<VirtualFile>& files, unsigned jobs,
                               const std::atomic_bool* cancelled = nullptr,
                               const std::function<void(std::size_t index, const Result& result)>& finished = {});
Result Link(const std::vector<std::string>& arguments);

struct Challenge {
    std::filesystem::path library;
    std::uint32_t expected = 0;
    Result compile;
    Result link;
};

struct PartBuild {
    std::filesystem::path object;
    Result result;
    double seconds = 0;
};

std::vector<VirtualFile> EmbeddedHeaders();
Challenge BuildChallenge(const std::filesystem::path& directory, std::uint16_t value, const std::vector<VirtualFile>& headers);
PartBuild CompilePart(const std::filesystem::path& source, const std::filesystem::path& moduleHeader, const std::filesystem::path& directory,
                      const std::vector<VirtualFile>& headers);

}

#endif
