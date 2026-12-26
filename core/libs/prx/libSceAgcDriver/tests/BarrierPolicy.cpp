#include "prx/libSceAgcDriver/Graphics/include/BarrierPolicy.hpp"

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
    Require(!AgcDriver::BarrierPolicy::Decide(nullptr, nullptr, nullptr), "the default records every barrier");
    Require(AgcDriver::BarrierPolicy::Decide("1", nullptr, nullptr), "APS5_MERGE_BARRIERS=1 merges redundant barriers");
    Require(!AgcDriver::BarrierPolicy::Decide("0", nullptr, nullptr), "APS5_MERGE_BARRIERS=0 does not merge");
    Require(!AgcDriver::BarrierPolicy::Decide("", nullptr, nullptr), "an empty APS5_MERGE_BARRIERS does not merge");
    Require(!AgcDriver::BarrierPolicy::Decide("1", "1", nullptr), "APS5_FULL_BARRIERS records every barrier whatever APS5_MERGE_BARRIERS says");
    Require(!AgcDriver::BarrierPolicy::Decide("1", nullptr, "1"), "APS5_NO_BARRIER_ELISION records every leading barrier whatever APS5_MERGE_BARRIERS says");
    Require(!AgcDriver::BarrierPolicy::Decide(nullptr, "1", nullptr), "APS5_FULL_BARRIERS alone records every barrier");
    Require(!AgcDriver::BarrierPolicy::Decide(nullptr, nullptr, "1"), "APS5_NO_BARRIER_ELISION alone records every leading barrier");
}

void EnvironmentCase(std::string_view choice) {
    if (choice == "default") {
        Require(::getenv("APS5_MERGE_BARRIERS") == nullptr, "the default case starts without APS5_MERGE_BARRIERS");
        Require(::getenv("APS5_FULL_BARRIERS") == nullptr, "the default case starts without APS5_FULL_BARRIERS");
        Require(!AgcDriver::BarrierPolicy::Merge(), "without a variable the process merges no barrier");
    } else if (choice == "merge") {
        Require(::getenv("APS5_MERGE_BARRIERS") != nullptr, "the merge case is started with APS5_MERGE_BARRIERS=1");
        Require(AgcDriver::BarrierPolicy::Merge(), "APS5_MERGE_BARRIERS=1 in the environment merges redundant barriers");
    } else if (choice == "full") {
        Require(::getenv("APS5_FULL_BARRIERS") != nullptr, "the full case is started with APS5_FULL_BARRIERS=1");
        Require(!AgcDriver::BarrierPolicy::Merge(), "APS5_FULL_BARRIERS=1 in the environment records every barrier");
    } else if (choice == "elision") {
        Require(::getenv("APS5_NO_BARRIER_ELISION") != nullptr, "the elision case is started with APS5_NO_BARRIER_ELISION=1");
        Require(!AgcDriver::BarrierPolicy::Merge(), "APS5_NO_BARRIER_ELISION=1 in the environment records every leading barrier");
    }
}

}

int main(int argc, char** argv) {
    const std::string_view choice = argc > 1 ? argv[1] : "decision";
    if (choice == "decision") {
        DecisionCase();
    } else if (choice == "default" || choice == "merge" || choice == "full" || choice == "elision") {
        EnvironmentCase(choice);
    } else {
        std::fprintf(stderr, "usage: %s [decision|default|merge|full|elision]\n", argv[0]);
        return 2;
    }
    if (failures != 0) {
        std::fprintf(stderr, "RESULT FAIL barrier-policy case=%*.s failures=%d\n", static_cast<int>(choice.size()), choice.data(), failures);
        return 1;
    }
    std::printf("RESULT PASS barrier-policy case=%*.s\n", static_cast<int>(choice.size()), choice.data());
    return 0;
}
