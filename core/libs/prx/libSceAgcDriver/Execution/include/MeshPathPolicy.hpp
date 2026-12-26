#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_MESHPATHPOLICY_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_MESHPATHPOLICY_HPP

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <set>
#include <string_view>

namespace AgcDriver::MeshPathPolicy {

// A draw on the geometry path (ShaderPath::Geometry) needs a host mesh shader (VK_EXT_mesh_shader): its front program is
// a guest mesh program, or a vertex program that needs a workgroup, and without the extension it can be neither executed
// nor emulated (there is no geometry or tessellation route for it). Such a draw writes nothing, so by default it is
// skipped like a draw with no instance; APS5_NO_SKIP_UNSUPPORTED_MESH=1 restores the exception the driver threw before.
enum class Kind : std::uint8_t { Mesh, WorkgroupVertex };

inline Kind KindOf(bool hasGeometryBackProgram) noexcept {
    return hasGeometryBackProgram ? Kind::Mesh : Kind::WorkgroupVertex;
}

inline std::string_view KindName(Kind kind) noexcept {
    return kind == Kind::Mesh ? std::string_view("mesh") : std::string_view("workgroup-vertex");
}

inline bool Skip(bool pathIsGeometry, bool hostHasMeshShader) noexcept {
    return pathIsGeometry && !hostHasMeshShader;
}

inline bool Disabled(const char* noSkip) noexcept {
    return noSkip != nullptr && noSkip[0] != '\0' && std::strcmp(noSkip, "0") != 0;
}

inline bool SkipUnsupported() noexcept {
    static const bool skip = !Disabled(std::getenv("APS5_NO_SKIP_UNSUPPORTED_MESH"));
    return skip;
}

struct ProgramPair {
    std::uint64_t front;
    std::uint64_t back;
    bool operator<(const ProgramPair& other) const noexcept { return front != other.front ? front < other.front : back < other.back; }
};

// Counts every skipped draw and tells each program pair apart, so the line below is written once per pair.
class Tally {
public:
    // Returns true the first time a pair is seen.
    bool Note(ProgramPair pair) {
        std::lock_guard lock(mutex);
        ++total;
        if (!seen.insert(pair).second) return false;
        return true;
    }
    std::uint64_t Total() const {
        std::lock_guard lock(mutex);
        return total;
    }
    std::size_t Distinct() const {
        std::lock_guard lock(mutex);
        return seen.size();
    }

private:
    mutable std::mutex mutex;
    std::set<ProgramPair> seen;
    std::uint64_t total = 0;
};

inline std::size_t FormatLine(char* buffer, std::size_t capacity, Kind kind, ProgramPair pair) noexcept {
    return static_cast<std::size_t>(std::snprintf(buffer, capacity, "[gpu] mesh draw skipped: host has no mesh shader; kind=%.*s prog=0x%llx prog2=0x%llx\n",
        static_cast<int>(KindName(kind).size()), KindName(kind).data(), static_cast<unsigned long long>(pair.front), static_cast<unsigned long long>(pair.back)));
}

// Called for every skipped draw: one line per program pair, then only the running total grows.
inline void Note(Kind kind, ProgramPair pair) {
    static Tally tally;
    if (!tally.Note(pair)) return;
    char line[256];
    const auto length = FormatLine(line, sizeof(line), kind, pair);
    if (length == 0) return;
    std::fwrite(line, 1, length < sizeof(line) ? length : sizeof(line) - 1, stderr);
    std::fflush(stderr);
}

}

#endif
