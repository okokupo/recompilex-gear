#include "../player/GameMeta.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

void Check(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::exit(1);
}

void Put32(std::vector<std::uint8_t>& image, std::size_t at, std::uint32_t value) {
    for (std::size_t index = 0; index < 4; ++index) image[at + index] = static_cast<std::uint8_t>(value >> (8 * index));
}

void Put64(std::vector<std::uint8_t>& image, std::size_t at, std::uint64_t value) {
    Put32(image, at, static_cast<std::uint32_t>(value));
    Put32(image, at + 4, static_cast<std::uint32_t>(value >> 32));
}

void PutBig32(std::vector<std::uint8_t>& image, std::size_t at, std::uint32_t value) {
    for (std::size_t index = 0; index < 4; ++index) image[at + index] = static_cast<std::uint8_t>(value >> (8 * (3 - index)));
}

void PutBig64(std::vector<std::uint8_t>& image, std::size_t at, std::uint64_t value) {
    PutBig32(image, at, static_cast<std::uint32_t>(value >> 32));
    PutBig32(image, at + 4, static_cast<std::uint32_t>(value));
}

void Name(std::vector<std::uint8_t>& image, std::size_t at, const char* text) {
    std::memset(&image[at], 0, 16);
    std::memcpy(&image[at], text, std::strlen(text));
}

enum class Variant { Section, None, Foreign, ZeroFill, BadMagic, Truncated, LongCommand, ShortCommand, Oversized, WrongSegment };

constexpr std::size_t Command = 32, CodeSection = Command + 72, MetaSection = CodeSection + 80, Data = MetaSection + 80;
constexpr std::uint32_t Arm64 = 0x0100000c, X8664 = 0x01000007;

std::vector<std::uint8_t> Image(const std::string& text, Variant variant) {
    std::vector<std::uint8_t> image(Data + text.size() + 8, 0);
    Put32(image, 0, variant == Variant::BadMagic ? 0xcefaedfe : 0xfeedfacf);
    Put32(image, 4, Arm64);
    Put32(image, 12, 6);
    Put32(image, 16, variant == Variant::ShortCommand ? 2 : 1);
    Put32(image, 20, 232);
    if (variant == Variant::Truncated) {
        image.resize(Command + 100);
        return image;
    }
    Put32(image, Command, 0x19);
    Put32(image, Command + 4, variant == Variant::LongCommand ? 248 : 232);
    Name(image, Command + 8, variant == Variant::WrongSegment ? "__DATA" : "__TEXT");
    Put64(image, Command + 24, image.size());
    Put32(image, Command + 64, 2);
    Name(image, CodeSection, "__text");
    Name(image, CodeSection + 16, "__TEXT");
    Put64(image, CodeSection + 40, 4);
    Put32(image, CodeSection + 48, Data);
    const bool present = variant != Variant::None;
    Name(image, MetaSection, present ? "__rx_meta" : "__const");
    Name(image, MetaSection + 16, variant == Variant::Foreign ? "__DATA" : "__TEXT");
    Put64(image, MetaSection + 40, variant == Variant::Oversized ? (std::uint64_t(1) << 40) : text.size());
    Put32(image, MetaSection + 48, variant == Variant::ZeroFill ? 0 : Data + 8);
    std::memcpy(image.data() + Data + 8, text.data(), text.size());
    return image;
}

std::vector<std::uint8_t> Fat(const std::vector<std::uint8_t>& first, std::uint32_t firstType, const std::vector<std::uint8_t>& second,
                             std::uint32_t secondType, bool wide) {
    const std::size_t stride = wide ? 32 : 20;
    std::vector<std::uint8_t> image(8 + 2 * stride + 3, 0);
    image[0] = 0xca;
    image[1] = 0xfe;
    image[2] = 0xba;
    image[3] = wide ? 0xbf : 0xbe;
    PutBig32(image, 4, 2);
    std::size_t at = 8, start = image.size();
    for (const auto& slice : {std::make_pair(&first, firstType), std::make_pair(&second, secondType)}) {
        PutBig32(image, at, slice.second);
        if (wide) {
            PutBig64(image, at + 8, start);
            PutBig64(image, at + 16, slice.first->size());
        } else {
            PutBig32(image, at + 8, static_cast<std::uint32_t>(start));
            PutBig32(image, at + 12, static_cast<std::uint32_t>(slice.first->size()));
        }
        image.insert(image.end(), slice.first->begin(), slice.first->end());
        start += slice.first->size();
        at += stride;
    }
    return image;
}

void Write(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

std::string ReadAll(const char* path) {
    std::ifstream input(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
}

}

int main(int argc, char** argv) {
    using rx::player::FatArm64Slice;
    using rx::player::LibraryMetaText;
    using rx::player::MetaSection;
    namespace fs = std::filesystem;
    const std::string text = "{\"titleId\":\"TEST0001\",\"title\":\"Dreaming Sarah\",\"library\":\"Game-TEST0001.dylib\"}\n";
    const std::string utf8 = "{\"title\":\"\xe6\x8a\x96\xe9\x99\x8c\",\"library\":\"Game-TEST0002.dylib\"}\n";
    const auto image = Image(text, Variant::Section);
    const auto section = MetaSection({reinterpret_cast<const char*>(image.data()), Command + 232});
    Check(section && section->offset == Data + 8 && section->size == text.size(), "the section of a thin arm64 image from its header alone");
    for (const Variant variant : {Variant::None, Variant::ZeroFill, Variant::BadMagic, Variant::Truncated, Variant::LongCommand, Variant::ShortCommand, Variant::Oversized, Variant::WrongSegment}) {
        const auto other = Image(text, variant);
        Check(!MetaSection({reinterpret_cast<const char*>(other.data()), other.size()}), "an image without a usable section");
    }
    const auto foreign = Image(utf8, Variant::Foreign);
    Check(MetaSection({reinterpret_cast<const char*>(foreign.data()), foreign.size()}) != std::nullopt, "a section counts by the segment that holds it");
    Check(!MetaSection({}), "no bytes");
    Check(!MetaSection("0123456789abcdef01234567"), "a header only");

    const fs::path folder = fs::temp_directory_path() / ("rx-game-meta-" + std::to_string(getpid()));
    fs::remove_all(folder);
    fs::create_directories(folder);
    const fs::path file = folder / "library", wide = folder / "wide";
    Write(file, image);
    const auto fromFile = LibraryMetaText(file);
    Check(fromFile && *fromFile == text, "the text of a thin file");
    Write(file, Fat(image, Arm64, Image(utf8, Variant::Section), X8664, false));
    Check(LibraryMetaText(file) == fromFile, "a fat file with arm64 first");
    Write(wide, Fat(Image(utf8, Variant::Section), X8664, image, Arm64, true));
    Check(LibraryMetaText(wide) == fromFile, "a 64-bit fat file with arm64 second");
    Write(file, Fat(Image(utf8, Variant::Section), X8664, image, 0x0100000c ^ 1, false));
    const auto first = LibraryMetaText(file);
    Check(first && *first == utf8, "a fat file without arm64 reads its first slice");
    Write(file, Fat(image, Arm64, Image(utf8, Variant::Section), X8664, false));
    {
        std::ofstream output(file, std::ios::binary | std::ios::trunc);
        const auto bytes = Fat(image, Arm64, Image(utf8, Variant::Section), X8664, false);
        output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size() / 2));
    }
    Check(!LibraryMetaText(file), "a fat file cut inside its slice");
    for (const Variant variant : {Variant::None, Variant::Oversized, Variant::ZeroFill, Variant::Truncated}) {
        Write(file, Image(text, variant));
        Check(!LibraryMetaText(file), "a file without a usable section");
    }
    Write(file, image);
    {
        std::ofstream output(file, std::ios::binary | std::ios::trunc);
        output.write(reinterpret_cast<const char*>(image.data()), static_cast<std::streamsize>(Data));
    }
    Check(!LibraryMetaText(file), "a file that ends before its section");
    Write(file, Image(std::string("abc\0def", 7), Variant::Section));
    Check(!LibraryMetaText(file), "text with a NUL byte");
    Write(file, {});
    Check(!LibraryMetaText(file), "an empty file");
    Check(!LibraryMetaText(folder), "a folder");
    Check(!LibraryMetaText(folder / "missing"), "a missing file");
    const std::vector<std::uint8_t> header = {0xca, 0xfe, 0xba, 0xbe, 0xff, 0xff, 0xff, 0xff};
    Check(!FatArm64Slice({reinterpret_cast<const char*>(header.data()), header.size()}), "a fat header with too many slices");
    Check(!FatArm64Slice({reinterpret_cast<const char*>(header.data()), 5}), "a short fat header");
    fs::remove_all(folder);

    if (argc > 1) {
        Check(!LibraryMetaText(fs::path(argv[1])), "a real library without the section");
        std::printf("no embedded metadata: %s (%s bytes)\n", argv[1], std::to_string(fs::file_size(fs::path(argv[1]))).c_str());
    }
    if (argc > 3) {
        const auto embedded = LibraryMetaText(fs::path(argv[2]));
        Check(embedded && *embedded == ReadAll(argv[3]), "a real linked library carries the text it was linked with");
        std::printf("embedded metadata from %s: %s", argv[2], embedded->c_str());
    }
    std::puts("ok GameMeta: Mach-O __TEXT,__rx_meta section lookup from bytes and files, fat slices, damaged inputs");
    return 0;
}
