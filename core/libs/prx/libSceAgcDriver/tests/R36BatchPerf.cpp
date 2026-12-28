#include "prx/libSceAgcDriver/Graphics/include/R36BatchPerf.hpp"
#include <cstdio>
#include <vector>

namespace {
using namespace AgcDriver::Graphics::R36BatchPerf;
using namespace std::chrono;
Clock::time_point At(Word us) { return Clock::time_point(microseconds(us)); }
struct Work { Word program, variant; };
struct Entry { Word serial; Clock::time_point submittedAt; Word draws; std::vector<Work> work; };
bool Feed(Window& w, Word at, std::initializer_list<Entry> entries) {
    return w.Observe(entries.begin(), entries.end(), At(at));
}
int failed = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "failure at %d: %s\n", __LINE__, #x); ++failed; } } while (false)
void CheckTotals(const Totals& t) {
    CHECK(t.covered + t.gap == t.end - t.first);
    CHECK(t.frontLatency == t.covered + t.clip);
    CHECK(t.groups == t.solo.groups + t.mixed.groups + t.drawOnly.groups + t.other.groups);
    CHECK(t.covered == t.solo.us + t.mixed.us + t.drawOnly.us + t.other.us);
}
}
int main() {
    Window w;
    const Work a{11, 3}, b{11, 4};
    CHECK(!Feed(w, 10, {}));
    CHECK(!Feed(w, 1000100, {{1, At(100), 0, {a}}}));
    // Overlap, multiple submissions observed at once, repeated variant in the same group.
    CHECK(!Feed(w, 2000100, {{2, At(100100), 0, {a, a}}, {3, At(1700100), 0, {b}}}));
    CHECK(!Feed(w, 3000100, {{4, At(2500100), 2, {}}}));
    CHECK(!Feed(w, 3000100, {{5, At(3000100), 0, {a}}}));
    CHECK(Feed(w, 5000100, {{6, At(4000100), 0, {}}}));
    const auto r = w.Finish();
    const auto& t = r.t;
    CheckTotals(t);
    CHECK(t.first == 100 && t.end == 5000100 && t.groups == 5 && t.submits == 6 && t.merged == 1);
    CHECK(t.dispatches == 5 && t.draws == 2 && t.zero == 1 && t.invalid == 0 && t.discontinuities == 0);
    CHECK(t.covered == 3500000 && t.gap == 1500000 && t.clip == 900000 && t.submitMax == 1900000);
    CHECK(t.submitLatency == 4700000 && t.frontLatency == 4400000);
    CHECK(t.drawOnly.us == 500000 && t.other.us == 1000000 && t.mixed.us == 1000000);
    const auto& p = r.top[0];
    CHECK(p.variant == 3 && p.dispatches == 4 && p.present.groups == 3 && p.present.us == 2000000);
    CHECK(p.soloDispatches == 2 && p.solo.groups == 2 && p.solo.us == 1000000 && p.one.groups == 2);
    CHECK(r.top[1].variant == 4 && r.top[1].present.us == 1000000 && !r.top[1].solo.groups);
    // Cross-window overlap, a skipped serial, a mixed draw, and a later gap.
    CHECK(!Feed(w, 6000100, {{8, At(4000100), 0, {a, a}}}));
    CHECK(Feed(w, 11000100, {{9, At(9000100), 1, {a}}}));
    const auto next = w.Finish();
    CheckTotals(next.t);
    CHECK(next.t.discontinuities == 1 && next.t.first == t.end && next.t.gap == 3000000);
    CHECK(next.top[0].soloClip == 1000000 && next.top[0].soloMax == 1000000 && next.top[0].one.groups == 0);
    CHECK(next.t.mixed.groups == 1 && next.t.mixed.us == 2000000 && next.top[0].dispatches == 3);
    CHECK(!Feed(w, 11000000, {{10, At(11000100), 0, {a}}}));
    const auto bad = w.Finish();
    CheckTotals(bad.t);
    CHECK(bad.t.invalid && bad.t.zero == 1 && bad.t.end == next.t.end);
    Window full;
    for (Word i = 1; i <= 130; ++i) CHECK(!Feed(full, i, {{i, At(i-1), 0, {{i, 0}}}}));
    CHECK(Feed(full, 5000000, {{131, At(130), 0, {{1, 0}, {129, 0}}}}));
    const auto overflow = full.Finish();
    CheckTotals(overflow.t);
    CHECK(overflow.t.untracked == 3 && overflow.t.dispatches == 132 && overflow.t.solo.groups == 130);
    CHECK(overflow.t.mixed.groups == 1 && overflow.top[0].program == 1 && overflow.top[0].dispatches == 2);
    if (!failed) std::printf("R36 timing checks passed; window=%zu bytes\n", sizeof(Window));
    return failed != 0;
}
