#include "prx/libSceAgcDriver/Execution/include/R36HostPerf.hpp"
#include <cstdlib>

namespace {
using namespace AgcDriver::R36HostPerf;
void Check(bool ok) { if (!ok) std::abort(); }
struct Fake {
    static inline Us now = 100, cpu = 40, reads = 0, samples = 0;
    static Us Now() noexcept { ++reads; return now; }
    static Us Cpu() noexcept { ++samples; return cpu; }
};
struct Trace {
    static inline Window last{};
    static inline Us count = 0, previous = 100, elapsed = 0, processor = 0;
    static inline bool closed = false;
    static void Emit(const Names&, const Window& w, Us seq, Us first, Us end, Us cpu, bool final) noexcept {
        Check(seq == ++count && first == previous && end == Fake::now);
        Us total = w.gap.sum + w.empty.sum + w.ready.sum + w.stop.sum + w.skipped.sum;
        Us n = w.skipped.n;
        for (const auto& part : w.kinds) { total += part.sum; n += part.n; }
        Check(total == end - first && n == w.ready.n + w.empty.n);
        elapsed += total;
        last = w;
        previous = end;
        processor = cpu;
        closed = final;
        Fake::now += 19;
    }
    static Part Get(Kind kind) { return last.kinds[static_cast<std::size_t>(kind)]; }
};
using TestMeter = Meter<Fake, Trace>;
void Item(TestMeter& m, Kind kind, Us gap, Us take, Us work, bool empty = false,
          bool called = true, bool error = false, Us retire = 0) {
    Fake::now += gap; m.BeforeTake();
    Fake::now += take; m.Taken(empty);
    Fake::now += work; m.Finished(kind, called, error);
    Fake::now += retire; m.Retired();
}
}

int main() {
    Names labels{};
    TestMeter off(labels, false);
    Item(off, Kind::Draw, 0, 0, 0); off.Stopped();
    Check(!Fake::reads && !Fake::samples && !Trace::count);
    TestMeter meter(labels, true);
    Item(meter, Kind::Draw, 1, 2, 3);
    Item(meter, Kind::Draw, 4, 5, 6, true);
    Item(meter, Kind::DmaWrite, 7, 8, 9);
    Item(meter, Kind::Other, 0, 0, 0);
    Check(!Trace::count && Fake::reads == 13 && Fake::samples == 1);
    Fake::cpu += 31;
    Item(meter, Kind::Dispatch, 0, 0, Period - 45, false, true, false, 8);
    const auto& w = Trace::last;
    Check(Trace::count == 1 && !Trace::closed && Trace::elapsed == Period + 8 && Trace::processor == 31);
    const Part draw = Trace::Get(Kind::Draw);
    Check(draw.n == 2 && draw.sum == 9 && draw.peak == 6);
    Check(w.gap.sum == 20 && w.ready.sum == 10 && w.empty.sum == 5 && w.empty.n == 1);
    Check(Trace::Get(Kind::DmaWrite).sum == 9 && Trace::Get(Kind::DmaCopy).n == 0);
    Check(Trace::Get(Kind::Other).n == 1 && Trace::Get(Kind::Dispatch).peak == Period - 45);
    Fake::cpu = NoCpu;
    Item(meter, Kind::DmaCopy, 5, 2 * Period, 100, true, true, true);
    Check(Trace::count == 2 && Trace::processor == NoCpu && w.gap.sum == 24 && w.errors == 1);
    Check(!Trace::Get(Kind::Draw).n && Trace::Get(Kind::DmaCopy).sum == 100 && w.empty.peak == 2 * Period);
    Fake::cpu = 100;
    Item(meter, Kind::Dispatch, 0, 1, 2, false, false);
    Item(meter, Kind::IndirectDraw, 0, 1, 3 * Period);
    Check(Trace::count == 3 && Trace::processor == NoCpu && w.skipped.sum == 2 && !w.errors);
    Check(!Trace::Get(Kind::Dispatch).n && Trace::Get(Kind::IndirectDraw).peak == 3 * Period);
    for (std::size_t i = 0; i < Kinds; ++i) Item(meter, static_cast<Kind>(i), 0, 0, i);
    Fake::now += 2; meter.BeforeTake(); Fake::now += 27; meter.Stopped();
    Check(Trace::count == 4 && Trace::closed && w.stop.sum == 27 && w.gap.sum == 21);
    Check(Trace::elapsed == Trace::previous - 100 && Fake::samples == 5 && Trace::processor == 0);
    for (std::size_t i = 0; i < Kinds; ++i) Check(w.kinds[i].n == 1 && w.kinds[i].sum == i);
}
