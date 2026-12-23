#include "ElfImage.hpp"
#include "GuestImage.hpp"
#include "Translator.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

int Usage() {
    std::cerr << "usage: rx <input.elf> (-o <output.cpp> | --output-dir <directory> --parts <count> | --discover-only) [--function <name>]... [--report] [--stats] [--seed-pointers] [--seed-prologues] [--seed-entries]\n";
    return 2;
}

}

int main(int argc, char** argv) {
    try {
        const auto started = std::chrono::steady_clock::now();
        std::string input;
        std::string output;
        std::string directory;
        std::size_t parts = 0;
        std::vector<std::string> names;
        bool report = false;
        bool stats = false;
        bool discoverOnly = false;
        bool seedPointers = false;
        bool seedPrologues = false;
        bool seedEntries = false;
        for (int index = 1; index < argc; ++index) {
            const std::string argument = argv[index];
            if (argument == "-o" && index + 1 < argc) output = argv[++index];
            else if (argument == "--function" && index + 1 < argc) names.push_back(argv[++index]);
            else if (argument == "--output-dir" && index + 1 < argc) directory = argv[++index];
            else if (argument == "--parts" && index + 1 < argc) parts = std::stoul(argv[++index]);
            else if (argument == "--report") report = true;
            else if (argument == "--stats") stats = true;
            else if (argument == "--discover-only") discoverOnly = true;
            else if (argument == "--seed-pointers") seedPointers = true;
            else if (argument == "--seed-prologues") seedPrologues = true;
            else if (argument == "--seed-entries") seedEntries = true;
            else if (!argument.empty() && argument[0] != '-' && input.empty()) input = argument;
            else return Usage();
        }
        if (stats || discoverOnly) setenv("RX_STATS", "1", 1);
        if (seedPointers) setenv("RX_SEED_POINTERS", "1", 1);
        if (seedPrologues) setenv("RX_SEED_PROLOGUES", "1", 1);
        if (seedEntries) setenv("RX_SEED_ENTRIES", "1", 1);
        if (input.empty()) return Usage();
        if (!discoverOnly && (output.empty() == directory.empty() || directory.empty() != (parts == 0))) return Usage();

        const auto image = rx::ElfImage::Load(input);
        const auto jumps = rx::FindJumpImports(rx::ReadGuestImage(input));
        if (stats) {
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
            std::string segments;
            for (const auto& segment : image.Segments()) {
                segments += std::format(" [0x{:x}+0x{:x} {}{}]", segment.address, segment.size, segment.executable ? "E" : "-", image.Bytes(segment.address, segment.size).empty() ? " missing" : "");
            }
            std::cerr << std::format("rx-stats: loaded {} file_bytes={} table_functions={} segments={} elapsed_ms={}\n", input, std::filesystem::file_size(input),
                                     image.Functions().size(), segments, elapsed);
        }
        std::vector<rx::ImageSymbol> functions;
        if (names.empty()) {
            functions = rx::DiscoverFunctions(image, image.Functions());
        } else {
            for (const auto& name : names) {
                const auto function = image.FunctionNamed(name);
                if (!function) {
                    std::cerr << "rx: " << input << " has no function named " << name << "\n";
                    return 1;
                }
                functions.push_back(*function);
            }
            std::sort(functions.begin(), functions.end(), [](const rx::ImageSymbol& left, const rx::ImageSymbol& right) { return left.address < right.address; });
        }
        if (discoverOnly) {
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
            std::uint64_t bytes = 0;
            std::uint64_t largest = 0;
            std::uint64_t largestAddress = 0;
            std::size_t oversized = 0;
            for (const auto& function : functions) {
                bytes += function.size;
                if (function.size > largest) {
                    largest = function.size;
                    largestAddress = function.address;
                }
                if (function.size > (1ull << 20)) ++oversized;
            }
            std::cout << std::format("rx: discover-only {} functions, {} bytes covered, largest 0x{:x} bytes at 0x{:x}, {} over 1 MiB, {} ms\n", functions.size(), bytes, largest,
                                     largestAddress, oversized, elapsed);
            return 0;
        }

        rx::TranslationReport summary;
        if (directory.empty()) {
            const auto translation = rx::Translate(image, functions, jumps);
            std::ofstream stream(output, std::ios::binary);
            if (!stream) {
                std::cerr << "rx: cannot write " << output << "\n";
                return 1;
            }
            stream << translation.source;
            summary = translation.report;
        } else {
            summary = rx::TranslateSplitToDirectory(image, functions, parts, jumps, directory).report;
        }
        std::cout << "rx: " << summary.functions << " functions, " << summary.instructions << " instructions, " << summary.unsupportedInstructions
                  << " without a translation, " << summary.traps << " traps\n";
        if (report) {
            std::vector<std::pair<std::string, std::size_t>> missing(summary.unsupported.begin(), summary.unsupported.end());
            std::sort(missing.begin(), missing.end(), [](const auto& left, const auto& right) { return left.second > right.second; });
            for (const auto& [mnemonic, count] : missing) std::cout << "  " << count << "\t" << mnemonic << "\n";
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "rx: " << error.what() << "\n";
        return 1;
    }
}
