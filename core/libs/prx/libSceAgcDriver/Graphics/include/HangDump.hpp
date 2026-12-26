#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_HANGDUMP_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_HANGDUMP_HPP

#include "prx/libSceAgcDriver/Graphics/include/SubmitRing.hpp"

#include <array>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <span>
#include <string>
#include <vector>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#include <process.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace AgcDriver::HangDump {

inline constexpr std::size_t MaxPrograms = 16;
inline constexpr std::size_t MaxBytes = 32u << 20;
inline constexpr std::int64_t WindowUs = 30'000'000;

// One compute program a dispatch batch of the submit ring named: its guest address, the pipeline
// handle, the module identity of the `[pipecache]` lines, the translated SPIR-V and, when the
// driver still holds it, the guest shader binary.
struct Program {
    std::uint64_t program = 0;
    std::uintptr_t pipeline = 0;
    std::uint64_t moduleHigh = 0;
    std::uint64_t moduleLow = 0;
    std::vector<std::uint32_t> spirv;
    std::vector<std::uint32_t> guest;
};

// Fills the programs the ring named; nullptr when the driver holds nothing to dump.
using Provider = std::vector<Program> (*)(std::span<const std::uint64_t> programs, std::size_t maxPrograms) noexcept;

inline Provider& GetProvider() {
    static Provider provider = nullptr;
    return provider;
}

inline void SetProvider(Provider provider) noexcept { GetProvider() = provider; }

// Names the shader cache directory, whose parent is the game data directory (see RootDirectory).
using CacheDirectory = std::filesystem::path (*)();

inline CacheDirectory& GetCacheDirectoryProvider() {
    static CacheDirectory provider = nullptr;
    return provider;
}

inline void SetCacheDirectoryProvider(CacheDirectory provider) noexcept { GetCacheDirectoryProvider() = provider; }

inline void AppendHex(std::string& text, const std::uint8_t* bytes, std::size_t count) {
    static constexpr char digits[] = "0123456789abcdef";
    for (std::size_t index = 0; index < count; ++index) {
        text += digits[bytes[index] >> 4];
        text += digits[bytes[index] & 15];
    }
}

inline std::uint32_t RotateRight(std::uint32_t value, unsigned bits) { return (value >> bits) | (value << (32 - bits)); }

// SHA-256 of `data` (FIPS 180-4), as lowercase hex.
inline std::string Sha256Hex(std::span<const std::uint8_t> data) {
    static constexpr std::uint32_t constants[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    std::uint32_t state[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    const std::size_t total = data.size();
    std::vector<std::uint8_t> padded(data.begin(), data.end());
    padded.push_back(0x80);
    while (padded.size() % 64 != 56) padded.push_back(0);
    const std::uint64_t bits = static_cast<std::uint64_t>(total) * 8;
    for (int index = 7; index >= 0; --index) padded.push_back(static_cast<std::uint8_t>(bits >> (8 * index)));
    std::array<std::uint32_t, 64> schedule{};
    for (std::size_t offset = 0; offset < padded.size(); offset += 64) {
        for (unsigned index = 0; index < 16; ++index)
            schedule[index] = (static_cast<std::uint32_t>(padded[offset + index * 4]) << 24) | (static_cast<std::uint32_t>(padded[offset + index * 4 + 1]) << 16) | (static_cast<std::uint32_t>(padded[offset + index * 4 + 2]) << 8) | padded[offset + index * 4 + 3];
        for (unsigned index = 16; index < 64; ++index) {
            const std::uint32_t s0 = RotateRight(schedule[index - 15], 7) ^ RotateRight(schedule[index - 15], 18) ^ (schedule[index - 15] >> 3);
            const std::uint32_t s1 = RotateRight(schedule[index - 2], 17) ^ RotateRight(schedule[index - 2], 19) ^ (schedule[index - 2] >> 10);
            schedule[index] = schedule[index - 16] + s0 + schedule[index - 7] + s1;
        }
        std::uint32_t a = state[0], b = state[1], c = state[2], d = state[3], e = state[4], f = state[5], g = state[6], h = state[7];
        for (unsigned index = 0; index < 64; ++index) {
            const std::uint32_t sum1 = RotateRight(e, 6) ^ RotateRight(e, 11) ^ RotateRight(e, 25);
            const std::uint32_t choose = (e & f) ^ (~e & g);
            const std::uint32_t first = h + sum1 + choose + constants[index] + schedule[index];
            const std::uint32_t sum0 = RotateRight(a, 2) ^ RotateRight(a, 13) ^ RotateRight(a, 22);
            const std::uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t second = sum0 + majority;
            h = g;
            g = f;
            f = e;
            e = d + first;
            d = c;
            c = b;
            b = a;
            a = first + second;
        }
        state[0] += a;
        state[1] += b;
        state[2] += c;
        state[3] += d;
        state[4] += e;
        state[5] += f;
        state[6] += g;
        state[7] += h;
    }
    std::string text;
    text.reserve(64);
    for (const auto word : state) {
        const std::uint8_t bytes[4] = {static_cast<std::uint8_t>(word >> 24), static_cast<std::uint8_t>(word >> 16), static_cast<std::uint8_t>(word >> 8), static_cast<std::uint8_t>(word)};
        AppendHex(text, bytes, 4);
    }
    return text;
}

inline std::string Sha256Hex(std::span<const std::uint32_t> words) {
    return Sha256Hex(std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(words.data()), words.size() * sizeof(std::uint32_t)));
}

// Where the dumps go: APS5_HANG_DUMP_DIR when set, else the game data directory the launcher put
// the shader cache under (<data>/ShaderCache/<game> -> <data>/<game>, where env.txt lives); empty
// when neither is known.
inline std::filesystem::path RootDirectory(const std::filesystem::path& cacheDirectory) {
    if (const char* override = std::getenv("APS5_HANG_DUMP_DIR"); override != nullptr && override[0] != '\0') return std::filesystem::path(override);
    if (cacheDirectory.empty()) return {};
    const auto game = cacheDirectory.filename();
    if (game.empty() || game == "." || game == ".." || cacheDirectory.parent_path().filename() != "ShaderCache") return {};
    return cacheDirectory.parent_path().parent_path() / game;
}

inline bool MakeDirectory(const std::filesystem::path& path) {
    std::error_code error;
    std::filesystem::create_directories(path, error);
    return !error;
}

// Writes `bytes` to `path` and makes sure they reached the storage before returning.
inline bool WriteFileSync(const std::filesystem::path& path, const void* data, std::size_t bytes, std::string& reason) {
#ifdef _WIN32
    const int handle = _wopen(path.c_str(), _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY, _S_IREAD | _S_IWRITE);
    if (handle < 0) {
        reason = "cannot open";
        return false;
    }
    const auto written = _write(handle, static_cast<const char*>(data), static_cast<unsigned>(bytes));
    const auto committed = _commit(handle);
    _close(handle);
    if (written < 0 || static_cast<std::size_t>(written) != bytes || committed != 0) {
        reason = "short write";
        return false;
    }
    return true;
#else
    const int handle = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (handle < 0) {
        reason = std::string("cannot open: ") + std::strerror(errno);
        return false;
    }
    const auto* cursor = static_cast<const std::uint8_t*>(data);
    std::size_t left = bytes;
    while (left != 0) {
        const auto written = ::write(handle, cursor, left);
        if (written < 0) {
            reason = std::string("write: ") + std::strerror(errno);
            ::close(handle);
            return false;
        }
        cursor += written;
        left -= static_cast<std::size_t>(written);
    }
    const int synced = ::fsync(handle);
    ::close(handle);
    if (synced != 0) {
        reason = std::string("fsync: ") + std::strerror(errno);
        return false;
    }
    return true;
#endif
}

inline bool Enabled() {
    static const bool enabled = std::getenv("APS5_NO_HANG_DUMP") == nullptr;
    return enabled;
}

// Writes every program under <root>/gpu-hang/<Unix seconds>/ and one `[gpu] hang-dump` line per
// file to `log`; the at most MaxPrograms programs or MaxBytes together, whichever comes first.
inline std::size_t Write(const std::filesystem::path& root, std::span<const Program> programs, std::FILE* log) noexcept {
    try {
        if (root.empty()) {
            if (log != nullptr) std::fprintf(log, "[gpu] hang-dump skipped: no game data directory (set APS5_HANG_DUMP_DIR)\n");
            return 0;
        }
        const auto directory = root / "gpu-hang" / std::to_string(static_cast<long long>(std::chrono::system_clock::to_time_t(std::chrono::system_clock::now())));
        if (!MakeDirectory(directory)) {
            if (log != nullptr) std::fprintf(log, "[gpu] hang-dump skipped: cannot create %s\n", directory.string().c_str());
            return 0;
        }
        std::size_t files = 0;
        std::size_t bytes = 0;
        std::string manifest;
        for (const auto& program : programs) {
            if (files >= MaxPrograms * 2 || bytes >= MaxBytes) break;
            char name[48];
            std::snprintf(name, sizeof(name), "%llx.", static_cast<unsigned long long>(program.program));
            const auto write = [&](const char* extension, std::span<const std::uint32_t> words, const char* source) {
                if (words.empty() || files >= MaxPrograms * 2 || bytes >= MaxBytes) return;
                const auto path = directory / (std::string(name) + extension);
                const auto wordBytes = words.size() * sizeof(std::uint32_t);
                std::string reason;
                if (!WriteFileSync(path, words.data(), wordBytes, reason)) {
                    if (log != nullptr) std::fprintf(log, "[gpu] hang-dump failed %s: %s\n", path.string().c_str(), reason.c_str());
                    return;
                }
                ++files;
                bytes += wordBytes;
                const auto digest = Sha256Hex(words);
                char line[1024];
                const int size = std::snprintf(line, sizeof(line), "[gpu] hang-dump %s bytes=%zu sha256=%s prog=0x%llx pipe=0x%llx module=%016llx%016llx source=%s\n", path.string().c_str(), wordBytes, digest.c_str(),
                                               static_cast<unsigned long long>(program.program), static_cast<unsigned long long>(program.pipeline), static_cast<unsigned long long>(program.moduleHigh),
                                               static_cast<unsigned long long>(program.moduleLow), source);
                if (log != nullptr && size > 0) {
                    std::fwrite(line, 1, static_cast<std::size_t>(size), log);
                    std::fflush(log);
                }
                manifest += path.filename().string() + " " + std::to_string(wordBytes) + " " + digest + "\n";
            };
            write("spv", program.spirv, "spirv");
            write("guest.bin", program.guest, "guest");
        }
        if (files != 0) {
            std::string reason;
            const auto manifestPath = directory / "manifest.txt";
            if (!WriteFileSync(manifestPath, manifest.data(), manifest.size(), reason) && log != nullptr) std::fprintf(log, "[gpu] hang-dump failed %s: %s\n", manifestPath.string().c_str(), reason.c_str());
        }
        if (log != nullptr) std::fprintf(log, "[gpu] hang-dump %zu file(s), %zu bytes in %s\n", files, bytes, directory.string().c_str());
        return files;
    } catch (...) {
        return 0;
    }
}

// On a device loss: the programs the ring's dispatch batches named, written before the process ends.
inline std::size_t WriteRecent(std::FILE* log) noexcept {
    try {
        if (!Enabled()) return 0;
        const Provider provider = GetProvider();
        if (provider == nullptr) {
            if (log != nullptr) std::fprintf(log, "[gpu] hang-dump skipped: the driver holds no program source\n");
            return 0;
        }
        std::array<std::uint64_t, MaxPrograms> addresses{};
        const auto count = ::AgcDriver::SubmitRing::ProgramsForHang(WindowUs, addresses.data(), addresses.size());
        if (count == 0) {
            if (log != nullptr) std::fprintf(log, "[gpu] hang-dump skipped: the submit ring names no compute dispatch\n");
            return 0;
        }
        const auto programs = provider(std::span<const std::uint64_t>(addresses.data(), count), MaxPrograms);
        if (programs.empty()) {
            if (log != nullptr) std::fprintf(log, "[gpu] hang-dump skipped: none of the %zu program(s) is held any more\n", count);
            return 0;
        }
        const CacheDirectory cacheDirectory = GetCacheDirectoryProvider();
        return Write(RootDirectory(cacheDirectory != nullptr ? cacheDirectory() : std::filesystem::path{}), programs, log);
    } catch (...) {
        return 0;
    }
}

}

#endif
