#include "prx/libSceAgcDriver/Execution/include/R36QueuePerf.hpp"
#include <array>
#include <limits>

using namespace AgcDriver::R36QueuePerf;
namespace {
struct Batch {
    Word serial;
    Clock::time_point queueEnter, queueLeave;
    double gpuStartNs = 0, gpuEndNs = 0;
};
constexpr Word second = 1000000000;
Clock::time_point At(Word seconds) { return Clock::time_point{std::chrono::seconds(seconds)}; }
#define CHECK(x) do { if (!(x)) return __LINE__; } while (false)
}
int main() {
    static_assert(sizeof(Window) <= 256 && sizeof(Deferred) <= 256);
    Window w;
    Report out;
    const std::array a{Batch{1, At(1), At(3)}, Batch{2, At(5), At(5), 2, 2}};
    w.Observe(0, 2, 0, a, out);
    CHECK(!out.epoch && w.t.total == 2 * second);
    w.Observe(2, 2, 0, std::array<Batch, 0>{}, out);
    w.Observe(2, 3, 0, std::array{Batch{3, At(8), At(11), 2, 5}}, out);
    CHECK(out.epoch == 1 && out.Complete() && out.after == 0 && out.through == 3);
    CHECK(out.first == second && out.end == 11 * second && out.peak == 3 * second && out.total == 5 * second);
    CHECK(out.calls == 3 && out.zero == 1 && out.stamped == 1 && out.badStamp == 1 && out.unstamped == 1);
    // A second long group in the same retire pass may not overwrite a pending report.
    w.Observe(3, 4, 0, std::array{Batch{4, At(21), At(23)}}, out);
    CHECK(out.epoch == 1 && w.t.calls == 1);
    out = {};
    w.Observe(4, 5, 0, std::array{Batch{5, At(24), At(25)}}, out);
    CHECK(out.epoch == 2 && out.Complete() && out.first == 11 * second && out.total == 3 * second && out.after == 3);
    out = {};
    w.Observe(5, 9, 1, std::array{Batch{6, At(24), At(27)}, Batch{7, At(27), At(26)}, Batch{9, At(35), At(36), 1, std::numeric_limits<double>::infinity()}}, out);
    CHECK(!out.Complete() && out.epoch == 3 && out.expected == 4 && out.missing == 1 && out.found == 3);
    CHECK(out.invalid == 1 && out.overlap == second && out.breaks && out.badStamp == 1);
    out = {};
    w.Observe(10, 12, 0, std::array{Batch{11, At(40), At(41)}, Batch{11, At(43), At(46)}}, out);
    CHECK(!out.Complete() && out.breaks == 2);
    out = {};
    w.Observe(12, 11, 0, std::array<Batch, 0>{}, out);
    w.Observe(11, 13, 0, std::array{Batch{13, At(46), At(56)}}, out);
    CHECK(!out.Complete() && out.breaks == 2);
    Deferred deferred;
    w.Observe(13, 14, 0, std::array{Batch{14, At(57), At(66)}}, deferred.value);
    CHECK(deferred.value.Complete() && deferred.value.epoch == 6);
}
