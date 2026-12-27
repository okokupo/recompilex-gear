#include "prx/libSceAgcDriver/Execution/include/PipelineFailure.hpp"
#include "prx/libSceAgcDriver/Graphics/include/SceneEvidence.hpp"
#include <thread>
#include <string>

namespace {
std::string logText;
VKAPI_ATTR VkResult VKAPI_CALL RefuseModule(VkDevice, const VkShaderModuleCreateInfo*, const VkAllocationCallbacks*, VkShaderModule*) {
    return VK_ERROR_INITIALIZATION_FAILED;
}
int CaptureLog(std::FILE*, const char* text, std::size_t length) {
    logText.append(text, length);
    return 0;
}
void CheckTest(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
}

extern "C" void* LibcLogSinkAddress_nid_no_patch() {
    static std::atomic<LogSinkFn> sink{CaptureLog};
    return &sink;
}
extern "C" long long LibcLogTimestampMicros_nid_no_patch() { return -1; }

namespace AgcDriver::PipelineFailure {
std::filesystem::path Documents() {
    static const auto root = std::filesystem::temp_directory_path() / ("agc-evidence-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(root);
    return root;
}
void ReturnToHost() noexcept {}
}

int main() {
    using namespace AgcDriver;
    using namespace Graphics::SnapshotDiagnostic;
    namespace Fault = PipelineFailure;
    ComputePipelineCapture capture;
    capture.spirv = {119734787, 66304, 458752, 7, 0, 131089, 1, 196622, 0, 1, 327695, 5, 1, 1852399981, 0,
                     393232, 1, 17, 1, 1, 1, 262215, 2, 1, 17, 131091, 3, 196641, 4, 3, 262165, 5, 32, 0,
                     262194, 5, 2, 9, 327734, 3, 1, 0, 4, 131320, 6, 65789, 65592};
    capture.specialization.push_back({17, 29});
    capture.sets.push_back({0, {{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, 0}}});
    capture.pushConstants.push_back({VK_SHADER_STAGE_COMPUTE_BIT, 0, 16});
    const Fault::Origin origin({31, 52, 77, 32});
    CheckTest(Fault::LiteralGroupSize(capture.spirv) == std::array<std::uint32_t, 3>{1, 1, 1}, "literal group size missing");
    CheckTest(Fault::LiteralGroupSize(std::span(capture.spirv).first(18)) == std::array<std::uint32_t, 3>{}, "truncated local size accepted");
    {
        Fault::BuildTrace trace;
        ++trace.attempts;
        Fault::Counted(&RefuseModule)(VK_NULL_HANDLE, nullptr, nullptr, nullptr);
        CheckTest(Fault::RefusedModule("AGC graphics: vkCreateShaderModule: Vulkan result -3"), "module rejection bypasses retry");
        CheckTest(!Fault::RefusedModule("vkCreateShaderModule: Vulkan result -4") && !Fault::RefusedModule("vkCreateShaderModule: Vulkan result -30"), "wrong retry classification");
        CheckTest(trace.rejected && trace.modules == 1 && !trace.pipelines && Fault::last.module, "module refusal not counted");
        {
            Fault::BuildTrace inner;
            ++inner.attempts;
            Fault::Counted([] { return VK_SUCCESS; })();
            Fault::EffectiveResult(VK_ERROR_OUT_OF_HOST_MEMORY);
            CheckTest(inner.pipelines == 1 && Fault::last.raw == VK_SUCCESS && Fault::last.result == VK_ERROR_OUT_OF_HOST_MEMORY, "stale injected result");
        }
        ++trace.attempts;
        Fault::Counted([] { return VK_SUCCESS; })();
        CheckTest(Fault::building == &trace && trace.modules == 1 && trace.pipelines == 1 && trace.result == VK_SUCCESS, "nested retry leaked");
    }
    CheckTest(!Fault::building, "build scope leaked");
    Fault::Waiting ticket;
    std::atomic<bool> in{false}, finish{false};
    std::thread other([&] { Fault::Counted([&] {
        in = true;
        while (!finish.load()) std::this_thread::yield();
        return VK_SUCCESS;
    })(); });
    while (!in.load()) std::this_thread::yield();
    const auto result = Fault::Counted([] { return VK_ERROR_INITIALIZATION_FAILED; })();
    finish = true;
    other.join();
    CheckTest(result == VK_ERROR_INITIALIZATION_FAILED && Fault::last.running == 2 && Fault::last.waiting == 1 && Fault::active == 0, "wrong concurrency");
    ticket.Start();
    Fault::Compute({"compute", 0, 1, 2, 77, capture.spirv, "use"}, false, [&] { return capture; });
    const auto file = Fault::Documents() / "PipelineEvidence-r32" / "first" / "capture.aps5cp";
    CheckTest(ComputePipelineCapture::Read(file).Encode() == capture.Encode(), "capture mismatch");
    const auto error = std::make_exception_ptr(std::runtime_error("compute shader 0x4d: vkCreateComputePipelines: Vulkan result -3"));
    bool cancelled = false;
    try { std::rethrow_exception(Fault::Cancellation(error)); } catch (const ProcessShutdown&) { cancelled = true; }
    CheckTest(cancelled && Fault::queued == 0, "not cancelled");
    for (const char* text : {"vkCreateComputePipelines: Vulkan result -30", "vkCreateGraphicsPipelines: Vulkan result -4", "vkQueueSubmit: Vulkan result -3", "inconsistent overlapping guest snapshots"}) {
        const auto original = std::make_exception_ptr(std::runtime_error(text));
        CheckTest(Fault::Cancellation(original) == original, "unrelated error suppressed");
    }
    Selector selector;
    unsigned count = 0, full = 0;
    Activity a;
    for (Word n = 1; n <= 4000; ++n) {
        if (n == 2000) a.meshSerial = 88;
        if (n == 2030) a.meshDone = 88;
        const auto s = selector.Choose(n * 1000001, n == 1, n != 1, n, a);
        const auto t = selector.Transition(n, n >= 2500 && n < 3000 ? 2 : 0);
        if (n == 2000) CheckTest(s.triggers & 4, "submit starved");
        if (n == 2030) CheckTest((s.triggers & 8) && s.full, "completion starved");
        if (n == 2500 || n == 3000) CheckTest(t == (n == 2500 ? 64u : 128u), "lost brightness edge");
        count += (s.triggers | t) != 0;
        full += s.full;
    }
    CheckTest(count <= 24 && full == 2, "probe budget");
    const auto points = Grid(2752, 2064, {0, 258, 2752, 1548}, 2, SideStride);
    for (unsigned i = 0; i < GridCount; ++i) {
        CheckTest(points[i].bufferOffset + 4 <= GridBytes && points[i].imageSubresource.baseArrayLayer == 2, "probe offset");
        if (i >= 5) CheckTest(points[i].imageOffset.y >= 258 && points[i].imageOffset.y < 1806, "letterbox included");
    }
    Selector cadence;
    SceneProbe p;
    Activity previous;
    p.width = p.height = p.sourceWidth = p.sourceHeight = 4;
    p.source = p.finalImage = VK_FORMAT_B8G8R8A8_UNORM;
    p.box = {0, 1, 4, 2};
    p.present = 0;
    p.fullFinal = p.fullSource = 64;
    std::array<std::byte, GridBytes + 128> data{};
    data[GridBytes + 16] = std::byte{127};
    p.frame = 1;
    p.selection.triggers = 1;
    p.Report(data, cadence, previous);
    p.selection.triggers = 0;
    p.frame = 2;
    std::fill_n(data.begin(), GridBytes, std::byte{255});
    p.Report(data, cadence, previous);
    p.frame = 3;
    std::fill_n(data.begin(), GridBytes, std::byte{0});
    p.Report(data, cadence, previous);
    for (const auto* expected : {"scene frame=2 trigger=40 transition=to-white", "scene frame=3 trigger=80 transition=from-white", "present=0", "mono_us=", "area=final-content samples=8 nonzeroRGB=1 max=127 bbox=0,1,0,1", "area=source-grid samples=40 nonzeroRGB=40"}) CheckTest(logText.find(expected) != std::string::npos, expected);
    std::printf("PASS capture decoded, counts active=2 queued=1, scene reports=%u full=%u late mesh and both changes\n", count, full);
}
