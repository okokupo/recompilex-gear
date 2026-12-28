#include "prx/libSceAgcDriver/Graphics/include/SceneEvidence.hpp"
#include <array>
#include <stdexcept>
#include <string>

namespace {
std::string output;
int Capture(std::FILE*, const char* text, std::size_t length) {
    output.append(text, length);
    return 0;
}

void Require(bool condition) {
    if (!condition) throw std::runtime_error("snapshot diagnostic regression");
}
}

extern "C" void* LibcLogSinkAddress_nid_no_patch() {
    static std::atomic<LogSinkFn> sink{Capture};
    return &sink;
}

extern "C" long long LibcLogTimestampMicros_nid_no_patch() { return -1; }

int main() {
    using namespace AgcDriver::Graphics::SnapshotDiagnostic;
    Note(Event::Budget, BudgetFormat, 32ull, 36ull, 28ull, 1);
    Note(Event::Pipeline, PipelineFormat, -7);
    Note(Event::Mesh, MeshFormat, 3ull, 91ull, 1, 0u);
    Note(Event::Submit, SubmitFormat, 3ull, 91ull, 0);
    Note(Event::Done, CompleteFormat, 3ull, 91ull, 1);
    Note(Event::Wait, WaitFormat, 32u, 123ull, 3u, 1ull, 255ull, 1, 0ull, "memory", 5ull);
    Note(Event::Present, FrameFormat, 2ull, 3u, 77ull, 1024u, 768u, 1, 0, 0, 1, 91ull);
    Note(Event::Present, PresentFormat, 2ull, 3u, -2);
    std::array<std::byte, 64> buf{};
    for (unsigned i = 0; i < buf.size(); ++i) buf[i] = std::byte(i);
    Pixels{2, "blit", VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM}.Report(buf);
    Pixels{3}.Report(buf);
    if (!Enabled()) {
        Require(output.empty());
        return 0;
    }
    for (const auto* line : {
        "budget limit=32 before=36 after=28 trimmed=1", "pipeline mesh=1 result=-7",
        "mesh recorder=3 serial=91 indirect=1 subdraw=0", "submit recorder=3 serial=91 result=0",
        "complete recorder=3 serial=91 wait=1", "wait queue=20 addr=7b function=3 ref=1 mask=ff sampled=1 lastMemory=0 reason=memory ms=5",
        "frame=2 image=3 src=4d width=1024 height=768 resident=1 uniform=0 clear=0 clearRGBA=0,0,0,1 recorderSerial=91",
        "present frame=2 image=3 result=-2", "pixels frame=2 side=source pass=blit format=44 centerRGBA=2,1,0,3 cornerMeanRGBA=12,11,10,13",
        "pixels frame=2 side=final pass=blit format=37 centerRGBA=32,33,34,35 cornerMeanRGBA=42,43,44,45",
        "pixels frame=3 side=source pass=unknown unavailable=1", "pixels frame=3 side=final pass=unknown unavailable=1"}) {
        const auto prefix = std::string("[snapshot] ") + line + " mono_us=";
        const auto at = output.find(prefix);
        Require(at != std::string::npos);
        unsigned long long mono = 0, tid = 0;
        Require(std::sscanf(output.c_str() + at + prefix.size(), "%llu tid=%llu", &mono, &tid) == 2);
        Require(mono <= MonotonicUs() && tid == ThreadTag());
    }
    const auto r = Locations(12, 6, 3, 32);
    Require(r[0].imageOffset.x == 6 && r[0].imageOffset.y == 3 && r[4].imageOffset.x == 11 && r[4].imageOffset.y == 5);
    Require(r[4].bufferOffset == 48 && r[4].imageSubresource.baseArrayLayer == 3);
    unsigned count = 0;
    for (unsigned i = 0; i < 99999; ++i) count += SampleFrame(i);
    Require(count == 16);
    ProducerQuota producer;
    unsigned selected = 0;
    for (unsigned i = 0; i < 512; ++i) selected += producer.Select(false, false, false, false, false, false) != 0;
    Require(selected == 8);
    Require(producer.Select(true, false, false, false, false, false) != 0);
    Require(producer.Select(false, false, false, false, false, false) != 0);
    Require(producer.Select(false, true, false, false, false, false) != 0);
    selected += 3;
    for (unsigned i = 0; i < 500; ++i) selected += producer.Select(i % 2 == 0, true, true, true, true, true) != 0;
    Require(selected == 64);

    for (unsigned a = 0; a != 4; ++a) {
        Survey raw;
        raw.Add(2, 3, (a << 30) | 0x3ffu, true);
        Require(raw.alphaMin == a * 85 && raw.alphaMax == a * 85 && raw.nonzero == 1 && raw.maximum == 1023);
    }
    Survey transparent;
    transparent.Add(0, 0, 0x000000ffu, false);
    Require(transparent.nonzero == 1 && transparent.alphaMax == 0);

    Selector selector;
    Activity previous;
    SceneProbe probe;
    probe.source = VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    probe.finalImage = VK_FORMAT_B8G8R8A8_UNORM;
    probe.ten = true;
    std::array<std::byte, GridBytes> grid{};
    const auto sample = [&](Word frame, unsigned src, unsigned dst) {
        output.clear();
        probe.frame = frame;
        std::memcpy(grid.data() + 5 * 4, &src, 4);
        std::memcpy(grid.data() + SideStride + 5 * 4, &dst, 4);
        probe.Report(grid, selector, previous);
    };
    sample(80, 0, 0);
    Require(output.empty());
    sample(81, 0x3ff, 0);
    Require(output.find("scene frame=81 trigger=100 ") != std::string::npos);
    Require(output.find("area=source-grid samples=40 nonzeroRGB=1 max=1023") != std::string::npos);
    Require(output.find("area=final-grid samples=40 nonzeroRGB=0") != std::string::npos);
    sample(81, 0, 0xff);
    Require(output.empty());
    sample(79, 0, 0xff);
    Require(output.empty());
    sample(82, 0x3ff, 0xff);
    Require(output.find("scene frame=82 trigger=400 ") != std::string::npos);
    sample(83, 0, 0);
    Require(output.find("scene frame=83 trigger=a00 ") != std::string::npos);
    sample(84, 3, 1);
    Require(output.find("scene frame=84 trigger=500 ") != std::string::npos);
    sample(85, 0, 0);
    Require(output.empty());
    for (unsigned i = 5; i < GridCount; ++i) std::memset(grid.data() + SideStride + 4 * i, 255, 4);
    sample(86, 0, ~0u);
    Require(output.find("transition=to-white") != std::string::npos);
    grid.fill(std::byte{});
    sample(87, 0, 0);
    Require(output.find("transition=from-white") != std::string::npos);
    Selector missing;
    probe.source = VK_FORMAT_UNDEFINED;
    probe.frame = 1;
    probe.Report(grid, missing, previous);
    probe.source = VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    probe.frame = 2;
    grid[20] = std::byte{1};
    output.clear();
    probe.Report(grid, missing, previous);
    Require(output.empty());

    Selector cadence;
    Activity work;
    unsigned reports = 0, full = 0;
    for (Word n = 1; n <= 4000; ++n) {
        if (n == 2000) work.meshSerial = 80;
        if (n == 2030) work.meshDone = 80;
        const auto pick = cadence.Choose(n * 100001, n == 1, n != 1, n, work);
        const auto level = n >= 2500 && n < 3000 ? 2 : int(n % 2);
        const auto edges = cadence.Transition(n, level, int(n % 2));
        const bool logged = cadence.Take(pick.triggers | edges);
        if (n == 2000) Require(logged && (pick.triggers & 4));
        if (n == 2030) Require(logged && (pick.triggers & 8) && pick.full);
        if (n == 2500 || n == 3000) Require(logged && edges == (n == 2500 ? 64u : 128u));
        reports += logged;
        full += pick.full;
    }
    Require(reports <= 24 && full == 2);
    Selector budget;
    for (unsigned n = 0; n < 8; ++n) Require(budget.Take(32));
    Require(!budget.Take(32) && !budget.Take(0x100));
    Require(budget.Take(8) && budget.Take(64) && budget.Take(128));

    constexpr Word a = 0x10000, b = 0x20000;
    const auto draw = [](Word owner, Word serial, Word target, unsigned width = 64) {
        Submitted(owner, serial, false, 1, 0, 0, 0, 0, 0, target, width, 32, 7);
    };
    draw(5, 1, a);
    draw(5, 2, b);
    Submitted(5, 3, false, 0, 1, 77, 1, 2, 3, 0, 0, 0, 0);
    Completed(6, 1, false);
    Require(CurrentActivity(5, 3, a, 64, 32).targetVaDoneAtRecord == 0);
    Completed(5, 1, false);
    const auto captured = CurrentActivity(5, 3, a, 64, 32);
    Require(captured.target == b && captured.targetRecorder == 5 && captured.targetSerial == 2);
    Require(captured.dispatchRecorder == 5 && captured.dispatchSerial == 3 && captured.targetVaSerial == 1);
    Require(captured.targetVaDoneAtRecord == 1);
    draw(5, 4, a);
    Require(CurrentActivity(5, 4, a, 64, 32).targetVaDoneAtRecord == 0);
    draw(6, 5, a);
    draw(5, 6, a, 128);
    Require(CurrentActivity(5, 6, a, 64, 32).targetVaSerial == 4);
    Require(CurrentActivity(5, 3, a, 64, 32).targetVaSerial == 1);
    Require(CurrentActivity(5, 6, b, 64, 31).targetVaSerial == 0);
    Require(CurrentActivity(5, 6, 0, 64, 32).targetVaSerial == 0);
    probe.activity = captured;
    probe.address = a;
    probe.frame = 90;
    probe.selection.triggers = 2;
    output.clear();
    probe.Report(grid, selector, previous);
    Require(output.find("targetBatch=5:2 dispatchBatch=5:3 blitThrough=5:3 targetVaSerial=1 targetVaDoneAtRecord=1") != std::string::npos);
    for (Word serial = 7; serial < 40; ++serial) draw(5, serial, b);
    Require(CurrentActivity(5, 39, a, 64, 32).targetVaSerial == 0);
    Require(CurrentActivity(5, 39, a, 64, 32).targetVaDoneAtRecord == -1);
    probe.metadataOnly = true;
    probe.time = 1;
    probe.frame = 119;
    probe.selection = {};
    probe.activity.dispatches = previous.dispatches + 3u;
    const auto observed = selector.observed;
    output.clear();
    probe.Report({}, selector, previous);
    Require(output.empty());
    probe.frame = 120;
    probe.Report({}, selector, previous);
    Require(output.find("transition=unobserved") != std::string::npos);
    Require(output.find("status=metadata-only") != std::string::npos);
    Require(output.find("dispatchDelta=3 ") != std::string::npos);
    Require(output.find("gridCenterRaw") == std::string::npos && output.find("stats frame") == std::string::npos);
    Require(selector.observed == observed);
    probe.frame = 121;
    probe.selection.triggers = 2;
    output.clear();
    probe.Report({}, selector, previous);
    Require(output.find("source frame=121 ") != std::string::npos);
    probe.selection = {};
    probe.frame = 122;
    probe.time += 9999999u;
    output.clear();
    probe.Report({}, selector, previous);
    Require(output.empty());
    ++probe.time;
    ++probe.frame;
    probe.Report({}, selector, previous);
    Require(output.find("source frame=123 ") != std::string::npos);
    return 0;
}
