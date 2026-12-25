#include "rx/Runtime.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {

constexpr std::uint64_t kSentinel = 0x5555aaaa5555aaaa;
constexpr std::uint64_t kReturnAddress = 0x1122334455667788;

struct Export {
    std::string name;
    bool returnsVoid = false;
};

bool ReadExports(const char* path, std::vector<Export>& exports) {
    std::ifstream input(path);
    if (!input) {
        std::printf("FAIL cannot read the exports file %s\n", path);
        return false;
    }
    std::string line;
    while (std::getline(input, line)) {
        const std::size_t space = line.find(' ');
        Export item;
        item.name = line.substr(0, space);
        if (item.name.empty()) {
            continue;
        }
        item.returnsVoid = space != std::string::npos && line.compare(space + 1, std::string::npos, "void") == 0;
        exports.push_back(item);
    }
    return true;
}

bool ReadExpected(int argc, char** argv, std::unordered_map<std::string, std::uint64_t>& expected) {
    for (int index = 2; index < argc; ++index) {
        const char* equals = std::strchr(argv[index], '=');
        if (equals == nullptr || equals == argv[index]) {
            std::printf("FAIL argument %s: expected <export>=<guest rax in hexadecimal>\n", argv[index]);
            return false;
        }
        char* end = nullptr;
        const std::uint64_t value = std::strtoull(equals + 1, &end, 16);
        if (end == equals + 1 || *end != '\0') {
            std::printf("FAIL argument %s: expected <export>=<guest rax in hexadecimal>\n", argv[index]);
            return false;
        }
        expected[std::string(argv[index], static_cast<std::size_t>(equals - argv[index]))] = value;
    }
    return true;
}

}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: rx_bridge_gate <exports file> [<export>=<guest rax in hexadecimal>...]\n");
        return 2;
    }
    std::vector<Export> exports;
    std::unordered_map<std::string, std::uint64_t> expected;
    if (!ReadExports(argv[1], exports) || !ReadExpected(argc, argv, expected)) {
        return 2;
    }
    int failures = 0;
    int bridged = 0;
    std::unordered_set<std::string> listed;
    for (const Export& item : exports) {
        listed.insert(item.name);
        void* address = dlsym(RTLD_DEFAULT, item.name.c_str());
        if (address == nullptr) {
            ++failures;
            std::printf("FAIL %s: not exported by the linked library\n", item.name.c_str());
            continue;
        }
        const rx::GuestFunction bridge = rx::HostLookup(reinterpret_cast<std::uint64_t>(address));
        if (bridge == nullptr) {
            ++failures;
            std::printf("FAIL %s @%p: no rx bridge, so a recompiled game calling it stops with \"with no bridge\"\n", item.name.c_str(), address);
            continue;
        }
        ++bridged;
        alignas(16) static std::uint8_t stack[256];
        rx::GuestContext context{};
        const std::uint64_t rsp = reinterpret_cast<std::uint64_t>(stack) + sizeof(stack) - 16;
        context.gpr[rx::Rsp] = rsp;
        *reinterpret_cast<std::uint64_t*>(rsp) = kReturnAddress;
        context.gpr[rx::Rax] = kSentinel;
        bridge(&context);
        const unsigned long long result = static_cast<unsigned long long>(context.gpr[rx::Rax]);
        if (context.gpr[rx::Rsp] != rsp + 8) {
            ++failures;
            std::printf("FAIL %s: the bridge did not pop the guest return address (rsp %#llx)\n", item.name.c_str(), static_cast<unsigned long long>(context.gpr[rx::Rsp]));
        }
        const auto expectation = expected.find(item.name);
        if (expectation != expected.end()) {
            if (context.gpr[rx::Rax] != expectation->second) {
                ++failures;
                std::printf("FAIL %s: guest rax %#llx, expected %#llx\n", item.name.c_str(), result, static_cast<unsigned long long>(expectation->second));
            }
        } else if (item.returnsVoid && context.gpr[rx::Rax] != kSentinel) {
            ++failures;
            std::printf("FAIL %s: void export changed guest rax to %#llx\n", item.name.c_str(), result);
        }
    }
    for (const auto& entry : expected) {
        if (listed.find(entry.first) == listed.end()) {
            ++failures;
            std::printf("FAIL %s: an expected value is given for an export that the exports file does not list\n", entry.first.c_str());
        }
    }
    std::printf("RESULT %s exports=%d bridged=%d failures=%d\n", failures ? "FAIL" : "PASS", static_cast<int>(exports.size()), bridged, failures);
    return failures ? 1 : 0;
}
