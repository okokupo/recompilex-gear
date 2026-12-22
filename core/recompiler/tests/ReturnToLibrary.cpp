#include "../player/ReturnToLibrary.hpp"

#include <cstdio>
#include <cstdlib>
#include <limits>

using namespace rx::player;

static int checks = 0;
static int failures = 0;

static void Check(bool condition, const char* what) {
    ++checks;
    if (!condition) {
        std::fprintf(stderr, "FAIL %s\n", what);
        ++failures;
    }
}

static ParkVerdict Feed(ParkWatch& watch, double sample, int count) {
    ParkVerdict verdict = ParkVerdict::Waiting;
    for (int index = 0; index < count; ++index) verdict = watch.Observe(sample);
    return verdict;
}

int main() {
    ParkWatch parked;
    Check(parked.Observe(312.4) == ParkVerdict::Waiting, "a busy first sample keeps waiting");
    Check(parked.Observe(290.1) == ParkVerdict::Waiting, "a busy second sample keeps waiting");
    Check(parked.Observe(9.5) == ParkVerdict::Waiting, "a load above the quiet line is not quiet");
    Check(parked.Observe(12.1) == ParkVerdict::Waiting, "a middling load alone does not park the game");
    Check(parked.Observe(2.0) == ParkVerdict::Waiting && parked.Samples() == 5, "one quiet sample is not enough");
    Check(parked.Observe(1.5) == ParkVerdict::Parked && parked.Samples() == 6, "two quiet samples in a row park the game");

    ParkWatch running;
    Check(Feed(running, 420.0, 16) == ParkVerdict::StillRunning && running.Samples() == 16, "a game that stays busy ends the process at the deadline");

    ParkWatch middling;
    Check(Feed(middling, 20.0, 16) == ParkVerdict::Unverified, "a middling load at the deadline is unverified, not a park");

    ParkWatch edge;
    Check(Feed(edge, 60.0, 16) == ParkVerdict::StillRunning, "the running line is inclusive");
    ParkWatch justUnder;
    Check(Feed(justUnder, 59.9, 16) == ParkVerdict::Unverified, "a load just under the running line is unverified at the deadline");
    ParkWatch line;
    Check(line.Observe(8.0) == ParkVerdict::Waiting && line.Observe(8.0) == ParkVerdict::Waiting && line.Samples() == 2, "the quiet line is exclusive");

    ParkWatch unknown;
    Check(Feed(unknown, -1.0, 16) == ParkVerdict::Unverified, "a missing measurement never parks the game and never ends the process");

    ParkWatch nan;
    Check(Feed(nan, std::numeric_limits<double>::quiet_NaN(), 16) == ParkVerdict::Unverified, "a non-finite measurement counts as missing");

    ParkWatch spike;
    Check(Feed(spike, 3.0, 2) == ParkVerdict::Parked && spike.Samples() == 2, "the quiet streak starts from the first sample");
    ParkWatch reset;
    Check(reset.Observe(3.0) == ParkVerdict::Waiting && reset.Observe(40.0) == ParkVerdict::Waiting && reset.Observe(2.0) == ParkVerdict::Waiting &&
        reset.Observe(1.0) == ParkVerdict::Parked && reset.Samples() == 4, "a spike restarts the quiet streak");

    ParkWatch unmeasured;
    Check(unmeasured.Observe(-1.0) == ParkVerdict::Waiting && unmeasured.Observe(2.0) == ParkVerdict::Waiting && unmeasured.Observe(1.0) == ParkVerdict::Parked,
        "a missing measurement breaks the quiet streak");

    ParkWatch quick{ParkPolicy{8.0, 60.0, 1, 4}};
    Check(quick.Observe(5.0) == ParkVerdict::Parked && quick.Samples() == 1, "a policy of one quiet sample parks at once");
    ParkWatch slow{ParkPolicy{8.0, 60.0, 3, 3}};
    Check(Feed(slow, 1.0, 3) == ParkVerdict::Parked && slow.Samples() == 3, "the deadline still allows a park on its last sample");
    ParkWatch tight{ParkPolicy{8.0, 60.0, 4, 3}};
    Check(Feed(tight, 1.0, 3) == ParkVerdict::Unverified, "a quiet streak that cannot reach its length by the deadline is unverified");
    ParkWatch strict{ParkPolicy{8.0, 60.0, 2, 3}};
    Check(strict.Observe(70.0) == ParkVerdict::Waiting && strict.Observe(7.9) == ParkVerdict::Waiting && strict.Observe(65.0) == ParkVerdict::StillRunning,
        "only the last sample decides between running and unverified");

    if (failures == 0) std::printf("ok   return to library (%d checks)\n", checks);
    else std::printf("return to library: %d of %d checks failed\n", failures, checks);
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
