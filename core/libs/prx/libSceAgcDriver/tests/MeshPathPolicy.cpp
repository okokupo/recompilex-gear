#include "prx/libSceAgcDriver/Execution/include/MeshPathPolicy.hpp"

#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace {

int failures = 0;

void Require(bool condition, const char* what) {
    if (condition) return;
    ++failures;
    std::fprintf(stderr, "FAIL %s\n", what);
}

void DecisionCase() {
    Require(AgcDriver::MeshPathPolicy::Skip(true, false), "a geometry-path draw is skipped on a host without mesh shaders");
    Require(!AgcDriver::MeshPathPolicy::Skip(false, false), "a vertex-path draw is drawn on a host without mesh shaders");
    Require(!AgcDriver::MeshPathPolicy::Skip(true, true), "a geometry-path draw is drawn on a host with mesh shaders");
    Require(!AgcDriver::MeshPathPolicy::Skip(false, true), "a vertex-path draw is drawn on a host with mesh shaders");
    Require(!AgcDriver::MeshPathPolicy::Disabled(nullptr), "without APS5_NO_SKIP_UNSUPPORTED_MESH the skip is on");
    Require(!AgcDriver::MeshPathPolicy::Disabled(""), "an empty APS5_NO_SKIP_UNSUPPORTED_MESH leaves the skip on");
    Require(!AgcDriver::MeshPathPolicy::Disabled("0"), "APS5_NO_SKIP_UNSUPPORTED_MESH=0 leaves the skip on");
    Require(AgcDriver::MeshPathPolicy::Disabled("1"), "APS5_NO_SKIP_UNSUPPORTED_MESH=1 turns the skip off");
    Require(AgcDriver::MeshPathPolicy::Disabled("yes"), "any other value of APS5_NO_SKIP_UNSUPPORTED_MESH turns the skip off");
}

void KindCase() {
    Require(AgcDriver::MeshPathPolicy::KindOf(true) == AgcDriver::MeshPathPolicy::Kind::Mesh, "a geometry-front program with a back program is a mesh program");
    Require(AgcDriver::MeshPathPolicy::KindOf(false) == AgcDriver::MeshPathPolicy::Kind::WorkgroupVertex, "a geometry-front program without a back program is a vertex program that needs a workgroup");
    Require(AgcDriver::MeshPathPolicy::KindName(AgcDriver::MeshPathPolicy::Kind::Mesh) == "mesh", "the mesh kind is named mesh");
    Require(AgcDriver::MeshPathPolicy::KindName(AgcDriver::MeshPathPolicy::Kind::WorkgroupVertex) == "workgroup-vertex", "the vertex kind is named workgroup-vertex");
}

void TallyCase() {
    AgcDriver::MeshPathPolicy::Tally tally;
    const AgcDriver::MeshPathPolicy::ProgramPair first{0x1234, 0x5678}, again{0x1234, 0x5678}, other{0x1234, 0x9999}, third{0x99, 0x5678};
    Require(tally.Note(first), "the first skipped draw of a pair is reported");
    Require(!tally.Note(again), "the second skipped draw of a pair is only counted");
    Require(tally.Note(other), "a pair that differs in its second program is reported");
    Require(tally.Note(third), "a pair that differs in its first program is reported");
    Require(!tally.Note(first), "a pair seen before is only counted");
    Require(tally.Total() == 5, "every skipped draw is counted");
    Require(tally.Distinct() == 3, "the distinct pairs are counted apart from the draws");
    char line[256];
    const auto length = AgcDriver::MeshPathPolicy::FormatLine(line, sizeof(line), AgcDriver::MeshPathPolicy::Kind::Mesh, first);
    const std::string_view text(line, length);
    Require(text == "[gpu] mesh draw skipped: host has no mesh shader; kind=mesh prog=0x1234 prog2=0x5678\n", "the skip line names the kind and both programs");
    const auto vertexLength = AgcDriver::MeshPathPolicy::FormatLine(line, sizeof(line), AgcDriver::MeshPathPolicy::Kind::WorkgroupVertex, {0x10, 0});
    Require(std::string_view(line, vertexLength) == "[gpu] mesh draw skipped: host has no mesh shader; kind=workgroup-vertex prog=0x10 prog2=0x0\n", "the skip line of a workgroup vertex program names it");
}

void EnvironmentCase(std::string_view choice) {
    if (choice == "default") {
        Require(::getenv("APS5_NO_SKIP_UNSUPPORTED_MESH") == nullptr, "the default case starts without APS5_NO_SKIP_UNSUPPORTED_MESH");
        Require(AgcDriver::MeshPathPolicy::SkipUnsupported(), "without a variable the process skips unsupported mesh draws");
    } else if (choice == "zero") {
        Require(::getenv("APS5_NO_SKIP_UNSUPPORTED_MESH") != nullptr, "the zero case is started with APS5_NO_SKIP_UNSUPPORTED_MESH=0");
        Require(AgcDriver::MeshPathPolicy::SkipUnsupported(), "APS5_NO_SKIP_UNSUPPORTED_MESH=0 keeps skipping unsupported mesh draws");
    } else if (choice == "off") {
        Require(::getenv("APS5_NO_SKIP_UNSUPPORTED_MESH") != nullptr, "the off case is started with APS5_NO_SKIP_UNSUPPORTED_MESH=1");
        Require(!AgcDriver::MeshPathPolicy::SkipUnsupported(), "APS5_NO_SKIP_UNSUPPORTED_MESH=1 in the environment throws instead of skipping");
    }
}

}

int main(int argc, char** argv) {
    const std::string_view choice = argc > 1 ? argv[1] : "decision";
    if (choice == "decision") {
        DecisionCase();
    } else if (choice == "kind") {
        KindCase();
    } else if (choice == "tally") {
        TallyCase();
    } else if (choice == "default" || choice == "zero" || choice == "off") {
        EnvironmentCase(choice);
    } else {
        std::fprintf(stderr, "usage: %s [decision|kind|tally|default|zero|off]\n", argv[0]);
        return 2;
    }
    if (failures != 0) {
        std::fprintf(stderr, "RESULT FAIL mesh-path-policy case=%*.s failures=%d\n", static_cast<int>(choice.size()), choice.data(), failures);
        return 1;
    }
    std::printf("RESULT PASS mesh-path-policy case=%*.s\n", static_cast<int>(choice.size()), choice.data());
    return 0;
}
