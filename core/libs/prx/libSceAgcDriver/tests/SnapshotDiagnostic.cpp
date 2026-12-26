#include "prx/libSceAgcDriver/Graphics/include/SnapshotPixels.hpp"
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
    return 0;
}
