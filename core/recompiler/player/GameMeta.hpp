#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>

namespace rx::player {

struct MachOSection {
    std::uint64_t offset;
    std::uint64_t size;
};

struct FatSlice {
    std::uint64_t offset;
    std::uint64_t size;
};

inline constexpr std::size_t MetaHeaderLimit = std::size_t(16) << 20;
inline constexpr std::size_t MetaTextLimit = std::size_t(1) << 20;
inline constexpr std::uint32_t Arm64 = 0x0100000c;

inline std::uint32_t Little32(const std::uint8_t* bytes) {
    return std::uint32_t(bytes[0]) | std::uint32_t(bytes[1]) << 8 | std::uint32_t(bytes[2]) << 16 | std::uint32_t(bytes[3]) << 24;
}

inline std::uint64_t Little64(const std::uint8_t* bytes) {
    return std::uint64_t(Little32(bytes)) | std::uint64_t(Little32(bytes + 4)) << 32;
}

inline std::uint32_t Big32(const std::uint8_t* bytes) {
    return std::uint32_t(bytes[0]) << 24 | std::uint32_t(bytes[1]) << 16 | std::uint32_t(bytes[2]) << 8 | std::uint32_t(bytes[3]);
}

inline std::uint64_t Big64(const std::uint8_t* bytes) {
    return std::uint64_t(Big32(bytes)) << 32 | std::uint64_t(Big32(bytes + 4));
}

inline bool Named(const std::uint8_t* name, std::string_view expected) {
    return expected.size() < 16 && std::memcmp(name, expected.data(), expected.size()) == 0 && name[expected.size()] == 0;
}

inline std::optional<MachOSection> MetaSection(std::string_view image) {
    constexpr std::uint64_t header = 32, command = 8, segment = 72, section = 80;
    if (image.size() < header) return std::nullopt;
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(image.data());
    if (Little32(bytes) != 0xfeedfacfu) return std::nullopt;
    const std::uint64_t end = std::min<std::uint64_t>(header + Little32(bytes + 20), image.size());
    std::uint64_t cursor = header;
    std::optional<MachOSection> found;
    const std::uint32_t count = Little32(bytes + 16);
    std::uint32_t index = 0;
    for (; index < count && cursor + command <= end; ++index) {
        const std::uint64_t size = Little32(bytes + cursor + 4);
        if (size < command || size % 8 != 0 || size > end - cursor) return std::nullopt;
        const auto* entry = bytes + cursor;
        if (Little32(entry) == 0x19 && size >= segment && Named(entry + 8, "__TEXT")) {
            const std::uint64_t sections = Little32(entry + 64);
            if (segment + sections * section > size) return std::nullopt;
            for (std::uint64_t which = 0; which < sections; ++which) {
                const auto* item = entry + segment + which * section;
                if (!Named(item, "__rx_meta")) continue;
                const auto length = Little64(item + 40);
                const std::uint64_t offset = Little32(item + 48);
                if (length == 0 || offset == 0 || length > MetaTextLimit) return std::nullopt;
                found = MachOSection{offset, length};
            }
        }
        cursor += size;
    }
    return index == count ? found : std::nullopt;
}

inline std::optional<FatSlice> FatArm64Slice(std::string_view header) {
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(header.data());
    if (header.size() < 8 || bytes[0] != 0xca || bytes[1] != 0xfe || bytes[2] != 0xba || (bytes[3] != 0xbe && bytes[3] != 0xbf)) {
        return std::nullopt;
    }
    const bool wide = bytes[3] == 0xbf;
    const std::uint64_t stride = wide ? 32 : 20;
    const std::uint64_t count = std::min<std::uint32_t>(Big32(bytes + 4), 64);
    std::optional<FatSlice> first;
    for (std::uint64_t index = 0; index < count; ++index) {
        const std::uint64_t at = 8 + index * stride;
        if (at + stride > header.size()) break;
        const auto* arch = bytes + at;
        const FatSlice slice{wide ? Big64(arch + 8) : Big32(arch + 8), wide ? Big64(arch + 16) : Big32(arch + 12)};
        if (Big32(arch) == Arm64) return slice;
        if (!first) first = slice;
    }
    return first;
}

inline std::size_t ReadChunk(std::ifstream& input, std::uint64_t at, char* buffer, std::size_t size) {
    input.clear();
    input.seekg(static_cast<std::streamoff>(at), std::ios::beg);
    input.read(buffer, static_cast<std::streamsize>(size));
    return static_cast<std::size_t>(input.gcount());
}

inline std::optional<std::string> LibraryMetaText(const std::filesystem::path& path) {
    std::error_code error;
    const std::uint64_t total = std::filesystem::file_size(path, error);
    std::ifstream input(path, std::ios::binary);
    if (error || !input) return std::nullopt;
    char header[4096];
    const auto slice = FatArm64Slice({header, ReadChunk(input, 0, header, sizeof(header))});
    const std::uint64_t base = slice ? slice->offset : 0;
    const std::uint64_t limit = slice ? slice->size : total;
    char first[32];
    if (ReadChunk(input, base, first, sizeof(first)) != sizeof(first)) return std::nullopt;
    const std::uint32_t commands = Little32(reinterpret_cast<const std::uint8_t*>(first) + 20);
    if (commands > MetaHeaderLimit) return std::nullopt;
    std::string image(sizeof(first) + commands, '\0');
    if (ReadChunk(input, base, image.data(), image.size()) != image.size()) return std::nullopt;
    const auto section = MetaSection(image);
    if (!section || section->offset > limit || section->size > limit - section->offset) return std::nullopt;
    std::string text(static_cast<std::size_t>(section->size), '\0');
    if (ReadChunk(input, base + section->offset, text.data(), text.size()) != text.size()) return std::nullopt;
    if (text.find('\0') != std::string::npos) return std::nullopt;
    return text;
}

}
