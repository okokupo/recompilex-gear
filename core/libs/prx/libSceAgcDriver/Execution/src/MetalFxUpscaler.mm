#define VK_USE_PLATFORM_METAL_EXT
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <MetalFX/MetalFX.h>

#include "prx/libSceAgcDriver/Execution/include/MetalFxUpscaler.hpp"
#include <vulkan/vulkan_metal.h>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <tuple>

namespace AgcDriver {
namespace {

struct ScalerKey {
    std::uint32_t inputWidth;
    std::uint32_t inputHeight;
    std::uint32_t outputWidth;
    std::uint32_t outputHeight;
    bool operator<(const ScalerKey& other) const { return std::tie(inputWidth, inputHeight, outputWidth, outputHeight) < std::tie(other.inputWidth, other.inputHeight, other.outputWidth, other.outputHeight); }
};

struct Completion {
    std::mutex mutex;
    std::condition_variable changed;
    bool finished = false;
    long status = 0;
    double gpuEnd = 0;
    NSError* error = nil;
};

struct Outcome {
    bool ready = false;
    long readyMicros = 0;
    double gpuEnd = 0;
    bool queueRaised = false;
    char error[512] = "";
    const char* failure = nullptr;
    const char* status = "error";
    const char* verdict = "";
    bool notOurs = false;
};

constexpr ScalerKey kProbeKey{1920, 1080, 2560, 1440};
constexpr std::chrono::milliseconds kCompletionBudget{3000};
constexpr std::chrono::microseconds kCompletionPoll{250};
constexpr std::uint64_t kDetailedFrames = 3;
constexpr std::uint64_t kSteadyFrames = 300;
constexpr unsigned kMetal4 = 1u;
constexpr unsigned kClassic = 2u;

enum class Mode : std::uint8_t { Auto, Metal4, Classic };

bool Reached(id<MTLSharedEvent> event, std::uint64_t value, std::uint64_t& observed) noexcept {
    const auto deadline = std::chrono::steady_clock::now() + kCompletionBudget;
    for (;;) {
        observed = event.signaledValue;
        if (observed >= value) return true;
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(kCompletionPoll);
    }
}

bool Await(const std::shared_ptr<Completion>& completion, std::chrono::milliseconds budget) noexcept {
    const auto deadline = std::chrono::steady_clock::now() + budget;
    std::unique_lock<std::mutex> lock(completion->mutex);
    return completion->changed.wait_until(lock, deadline, [&] { return completion->finished; });
}

void Collect(const std::shared_ptr<Completion>& completion, Outcome& outcome) noexcept {
    std::lock_guard<std::mutex> lock(completion->mutex);
    outcome.gpuEnd = completion->gpuEnd;
    outcome.status = completion->status == 0 ? "feedback" : completion->status == static_cast<long>(MTLCommandBufferStatusCompleted) ? "completed" : "error";
    std::snprintf(outcome.error, sizeof(outcome.error), "%s/%ld %s", completion->error.domain.UTF8String ?: "nil", static_cast<long>(completion->error.code), completion->error.localizedDescription.UTF8String ?: "");
}

void Describe(NSError* error, Outcome& outcome) noexcept {
    std::snprintf(outcome.error, sizeof(outcome.error), "%s/%ld %s", error.domain.UTF8String ?: "nil", static_cast<long>(error.code), error.localizedDescription.UTF8String ?: "");
}

long MicrosSince(std::chrono::steady_clock::time_point from) noexcept {
    return static_cast<long>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - from).count());
}

bool IsZero(const char* text) {
    return text != nullptr && std::strtod(text, nullptr) == 0.0;
}

MTLFXSpatialScalerDescriptor* ScalerDescriptor(const ScalerKey& key) {
    MTLFXSpatialScalerDescriptor* descriptor = [MTLFXSpatialScalerDescriptor new];
    descriptor.inputWidth = key.inputWidth;
    descriptor.inputHeight = key.inputHeight;
    descriptor.outputWidth = key.outputWidth;
    descriptor.outputHeight = key.outputHeight;
    descriptor.colorTextureFormat = MTLPixelFormatBGRA8Unorm;
    descriptor.outputTextureFormat = MTLPixelFormatBGRA8Unorm;
    descriptor.colorProcessingMode = MTLFXSpatialScalerColorProcessingModePerceptual;
    return descriptor;
}

}

struct MetalFxUpscaler::Impl {
    PFN_vkExportMetalObjectsEXT exportObjects = nullptr;
    VkDevice device = VK_NULL_HANDLE;
    id<MTLDevice> metalDevice = nil;
    id<MTLCommandQueue> classicQueue = nil;
    id<MTLSharedEvent> sharedEvent = nil;
    id queue = nil;
    id compiler = nil;
    id scaler4 = nil;
    ScalerKey scaler4Key{};
    id scaler3 = nil;
    ScalerKey scaler3Key{};
    id allocator = nil;
    bool allocatorDone = false;
    Mode mode = Mode::Auto;
    const char* modeName = "auto";
    char modeLine[96] = "";
    bool metal4Open = false;
    bool classicOpen = false;
    bool metal4Dead = false;
    bool classicDead = false;
    char metal4Why[192] = "";
    char classicWhy[192] = "";
    std::map<ScalerKey, unsigned> refused;
    std::map<VkImage, id<MTLTexture>> textures;
    id<MTLTexture> source = nil;
    id<MTLTexture> target = nil;
    std::uint32_t contentWidth = 0;
    std::uint32_t contentHeight = 0;
    unsigned usable = 0;
    std::uint64_t frames = 0;
    std::uint64_t scaled = 0;
    std::uint64_t byMetal4 = 0;
    std::uint64_t byClassic = 0;
    std::uint64_t passed = 0;
    std::uint64_t failed = 0;
    double lastMs = 0.0;

    bool metal4Alive() const noexcept { return metal4Open && !metal4Dead; }
    bool classicAlive() const noexcept { return classicOpen && !classicDead; }

    id<MTLTexture> texture(VkImage image) {
        const auto found = textures.find(image);
        if (found != textures.end()) return found->second;
        VkExportMetalTextureInfoEXT info{VK_STRUCTURE_TYPE_EXPORT_METAL_TEXTURE_INFO_EXT};
        info.image = image;
        VkExportMetalObjectsInfoEXT objects{VK_STRUCTURE_TYPE_EXPORT_METAL_OBJECTS_INFO_EXT};
        objects.pNext = &info;
        exportObjects(device, &objects);
        const id<MTLTexture> exported = info.mtlTexture;
        textures[image] = exported;
        return exported;
    }
};

MetalFxUpscaler::MetalFxUpscaler(std::unique_ptr<Impl> implementation) noexcept : impl(std::move(implementation)) {}

MetalFxUpscaler::~MetalFxUpscaler() = default;

std::unique_ptr<MetalFxUpscaler> MetalFxUpscaler::Create(VkDevice device, VkInstance instance, PFN_vkGetInstanceProcAddr instanceProc, VkQueue queue, VkSemaphore timeline) noexcept {
    auto upscaler = std::unique_ptr<MetalFxUpscaler>(new MetalFxUpscaler(std::make_unique<Impl>()));
    auto& state = *upscaler->impl;
    const auto fail = [&upscaler](const char* why) { upscaler->status = why; upscaler->reason = why; return std::move(upscaler); };
    state.device = device;
    const char* processMode = std::getenv("ANYPS5_METALFX_MODE");
    NSString* foundationMode = NSProcessInfo.processInfo.environment[@"ANYPS5_METALFX_MODE"];
    const char* requestedMode = processMode != nullptr ? processMode : foundationMode.UTF8String;
    if (requestedMode != nullptr && *requestedMode != '\0') std::snprintf(state.modeLine, sizeof(state.modeLine), "ANYPS5_METALFX_MODE=%s", requestedMode);
    else std::snprintf(state.modeLine, sizeof(state.modeLine), "ANYPS5_METALFX_MODE is unset");
    if (requestedMode == nullptr || *requestedMode == '\0' || std::strcmp(requestedMode, "auto") == 0) {
        state.mode = Mode::Auto;
        state.modeName = "auto";
    } else if (std::strcmp(requestedMode, "metal4") == 0) {
        state.mode = Mode::Metal4;
        state.modeName = "metal4";
    } else if (std::strcmp(requestedMode, "classic") == 0 || std::strcmp(requestedMode, "metal3") == 0) {
        state.mode = Mode::Classic;
        state.modeName = "classic";
    } else {
        std::fprintf(stderr, "[present] MetalFX refuses %s: it must be auto, metal4 or classic; every frame uses FSR\n", state.modeLine);
        return fail("ANYPS5_METALFX_MODE must be auto, metal4 or classic");
    }
    const char* processSubmits = std::getenv("MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS");
    NSString* foundationSubmits = NSProcessInfo.processInfo.environment[@"MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS"];
    const char* moltenVkSubmits = foundationSubmits.UTF8String;
    const bool asynchronous = IsZero(processSubmits) || IsZero(moltenVkSubmits);
    upscaler->submits = asynchronous ? "off" : moltenVkSubmits != nullptr ? "on" : "unknown";
    upscaler->status = "the system is older than 26";
    upscaler->reason = upscaler->status;
    VkExportMetalDeviceInfoEXT deviceInfo{VK_STRUCTURE_TYPE_EXPORT_METAL_DEVICE_INFO_EXT};
    VkExportMetalCommandQueueInfoEXT queueInfo{VK_STRUCTURE_TYPE_EXPORT_METAL_COMMAND_QUEUE_INFO_EXT};
    queueInfo.queue = queue;
    VkExportMetalSharedEventInfoEXT eventInfo{VK_STRUCTURE_TYPE_EXPORT_METAL_SHARED_EVENT_INFO_EXT};
    eventInfo.semaphore = timeline;
    if (@available(iOS 26.0, macOS 26.0, *)) {
        if (asynchronous) return fail("MoltenVK submits its queues asynchronously (MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS=0); MetalFX needs synchronous queue submits, so remove the variable from the environment");
        upscaler->reason = "VK_EXT_metal_objects is unavailable";
        if (instanceProc != nullptr) state.exportObjects = reinterpret_cast<PFN_vkExportMetalObjectsEXT>(instanceProc(instance, "vkExportMetalObjectsEXT"));
        if (state.exportObjects != nullptr) {
            VkExportMetalObjectsInfoEXT objects{VK_STRUCTURE_TYPE_EXPORT_METAL_OBJECTS_INFO_EXT};
            objects.pNext = &deviceInfo;
            deviceInfo.pNext = &queueInfo;
            queueInfo.pNext = &eventInfo;
            state.exportObjects(device, &objects);
            if (deviceInfo.mtlDevice == nil) upscaler->reason = "MoltenVK exported no MTLDevice";
            else if (queueInfo.mtlCommandQueue == nil) upscaler->reason = "MoltenVK exported no MTLCommandQueue for the presentation queue";
            else if (eventInfo.mtlSharedEvent == nil) upscaler->reason = "the presentation timeline semaphore exports no MTLSharedEvent";
        }
        const bool exported = deviceInfo.mtlDevice != nil && queueInfo.mtlCommandQueue != nil && eventInfo.mtlSharedEvent != nil;
        state.metalDevice = deviceInfo.mtlDevice;
        state.classicQueue = queueInfo.mtlCommandQueue;
        state.sharedEvent = eventInfo.mtlSharedEvent;
        if (state.metalDevice == nil) state.metalDevice = MTLCreateSystemDefaultDevice();
        if (state.metalDevice == nil) return fail("no Metal device");
        upscaler->support.metal3Scaler = [MTLFXSpatialScalerDescriptor supportsDevice:state.metalDevice];
        upscaler->support.metal4Scaler = [MTLFXSpatialScalerDescriptor supportsMetal4FX:state.metalDevice];
        std::snprintf(state.metal4Why, sizeof(state.metal4Why), "not asked for");
        std::snprintf(state.classicWhy, sizeof(state.classicWhy), "not asked for");
        if (state.mode != Mode::Classic) {
            if (!upscaler->support.metal4Scaler) std::snprintf(state.metal4Why, sizeof(state.metal4Why), "this GPU has no Metal 4 spatial scaler");
            else {
                NSError* error = nil;
                state.compiler = [state.metalDevice newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:&error];
                if (state.compiler == nil) {
                    std::snprintf(state.metal4Why, sizeof(state.metal4Why), "no Metal 4 compiler (%s/%ld)", error.domain.UTF8String ?: "?", static_cast<long>(error.code));
                } else {
                    upscaler->support.compiler = true;
                    state.queue = [state.metalDevice newMTL4CommandQueueWithDescriptor:[MTL4CommandQueueDescriptor new] error:&error];
                    if (state.queue == nil) {
                        std::snprintf(state.metal4Why, sizeof(state.metal4Why), "no Metal 4 command queue (%s/%ld)", error.domain.UTF8String ?: "?", static_cast<long>(error.code));
                    } else {
                        upscaler->support.queue = true;
                        id<MTL4FXSpatialScaler> scaler = [ScalerDescriptor(kProbeKey) newSpatialScalerWithDevice:state.metalDevice compiler:state.compiler];
                        if (scaler == nil) {
                            std::snprintf(state.metal4Why, sizeof(state.metal4Why), "the device makes no Metal 4 spatial scaler for %ux%u to %ux%u", kProbeKey.inputWidth, kProbeKey.inputHeight, kProbeKey.outputWidth, kProbeKey.outputHeight);
                        } else {
                            state.scaler4 = scaler;
                            state.scaler4Key = kProbeKey;
                            upscaler->support.scaler = true;
                            upscaler->support.colorTextureUsage = static_cast<std::uint32_t>(scaler.colorTextureUsage);
                            upscaler->support.outputTextureUsage = static_cast<std::uint32_t>(scaler.outputTextureUsage);
                            state.metal4Open = true;
                            std::snprintf(state.metal4Why, sizeof(state.metal4Why), "ready");
                        }
                    }
                }
            }
        }
        if (state.mode != Mode::Metal4) {
            if (!upscaler->support.metal3Scaler) std::snprintf(state.classicWhy, sizeof(state.classicWhy), "this GPU has no Metal 3 spatial scaler");
            else if (state.classicQueue == nil) std::snprintf(state.classicWhy, sizeof(state.classicWhy), "MoltenVK exported no presentation MTLCommandQueue to encode into");
            else {
                id<MTLFXSpatialScaler> scaler = [ScalerDescriptor(kProbeKey) newSpatialScalerWithDevice:state.metalDevice];
                if (scaler == nil) {
                    std::snprintf(state.classicWhy, sizeof(state.classicWhy), "the device makes no Metal 3 spatial scaler for %ux%u to %ux%u", kProbeKey.inputWidth, kProbeKey.inputHeight, kProbeKey.outputWidth, kProbeKey.outputHeight);
                } else {
                    state.scaler3 = scaler;
                    state.scaler3Key = kProbeKey;
                    state.classicOpen = true;
                    std::snprintf(state.classicWhy, sizeof(state.classicWhy), "ready");
                }
            }
        }
        const bool any = state.metal4Open || state.classicOpen;
        const char* why = state.mode == Mode::Metal4 ? state.metal4Why : state.mode == Mode::Classic ? state.classicWhy : "the device offers no usable spatial scaler";
        if (!any) {
            upscaler->status = why;
            upscaler->reason = why;
        } else {
            upscaler->status = "ready";
        }
        std::fprintf(stderr, "[present] MetalFX plan: mode %s (%s): Metal 4 path %s%s; Metal 3 path %s%s\n", state.modeName, state.modeLine, state.metal4Open ? "open" : "closed",
            state.metal4Open ? "" : state.metal4Why, state.classicOpen ? "open" : "closed", state.classicOpen ? "" : state.classicWhy);
        if (!exported || !any) return upscaler;
        upscaler->available = true;
        if (state.metal4Open && state.classicOpen) upscaler->reason = "mode auto: the Metal 4 spatial scaler on a private Metal 4 queue, completion taken from its commit feedback; if it fails once, the Metal 3 spatial scaler encoded into MoltenVK's presentation queue";
        else if (state.metal4Open) upscaler->reason = "mode metal4: the Metal 4 spatial scaler on a private Metal 4 queue, completion taken from its commit feedback and from the shared event the queue signals";
        else upscaler->reason = "mode classic: the Metal 3 spatial scaler encoded into MoltenVK's presentation queue, which runs it after the presentation submit and before the present";
    }
    return upscaler;
}

bool MetalFxUpscaler::Select(VkImage stage, std::uint32_t contentWidth, std::uint32_t contentHeight, VkImage destination, std::uint32_t outputWidth, std::uint32_t outputHeight) noexcept {
    if (!available) return false;
    auto& state = *this->impl;
    @try {
        state.source = state.texture(stage);
        state.target = state.texture(destination);
        ScalerKey key{static_cast<std::uint32_t>(state.source.width), static_cast<std::uint32_t>(state.source.height), outputWidth, outputHeight};
        state.usable = 0;
        if (@available(iOS 26.0, macOS 26.0, *)) {
            const bool taken = state.source != nil && state.target != nil
                && state.source.pixelFormat == MTLPixelFormatBGRA8Unorm && state.target.pixelFormat == MTLPixelFormatBGRA8Unorm
                && state.source.width >= static_cast<NSInteger>(contentWidth) && state.source.height >= static_cast<NSInteger>(contentHeight)
                && state.target.width == static_cast<NSInteger>(outputWidth) && state.target.height == static_cast<NSInteger>(outputHeight);
            const auto refused = state.refused.find(key);
            const unsigned refusedPaths = refused == state.refused.end() ? 0 : refused->second;
            if (taken && state.metal4Alive() && (refusedPaths & kMetal4) == 0) {
                id<MTL4FXSpatialScaler> scaler = state.scaler4;
                if (scaler == nil || state.scaler4Key < key || key < state.scaler4Key) {
                    scaler = [ScalerDescriptor(key) newSpatialScalerWithDevice:state.metalDevice compiler:state.compiler];
                    if (scaler == nil) {
                        state.refused[key] |= kMetal4;
                        std::fprintf(stderr, "[present] MetalFX refused a %ux%u to %ux%u scaler on the Metal 4 path; that path uses the other or FSR for those sizes\n", key.inputWidth, key.inputHeight, key.outputWidth, key.outputHeight);
                    } else {
                        state.scaler4 = scaler;
                        state.scaler4Key = key;
                    }
                }
                if (scaler != nil && (state.source.usage & scaler.colorTextureUsage) == scaler.colorTextureUsage && (state.target.usage & scaler.outputTextureUsage) == scaler.outputTextureUsage) state.usable |= kMetal4;
            }
            if (taken && state.classicAlive() && (refusedPaths & kClassic) == 0) {
                id<MTLFXSpatialScaler> scaler = state.scaler3;
                if (scaler == nil || state.scaler3Key < key || key < state.scaler3Key) {
                    scaler = [ScalerDescriptor(key) newSpatialScalerWithDevice:state.metalDevice];
                    if (scaler == nil) {
                        state.refused[key] |= kClassic;
                        std::fprintf(stderr, "[present] MetalFX refused a %ux%u to %ux%u scaler on the Metal 3 path; that path uses the other or FSR for those sizes\n", key.inputWidth, key.inputHeight, key.outputWidth, key.outputHeight);
                    } else {
                        state.scaler3 = scaler;
                        state.scaler3Key = key;
                    }
                }
                if (scaler != nil && (state.source.usage & scaler.colorTextureUsage) == scaler.colorTextureUsage && (state.target.usage & scaler.outputTextureUsage) == scaler.outputTextureUsage) state.usable |= kClassic;
            }
        } else {
            return false;
        }
        if (state.usable == 0) {
            ++state.passed;
            return false;
        }
        state.contentWidth = contentWidth;
        state.contentHeight = contentHeight;
        return true;
    } @catch (NSException*) {
        return false;
    }
}

bool MetalFxUpscaler::Submit(std::uint64_t readyValue, std::uint64_t doneValue) noexcept {
    if (!available) return false;
    auto& state = *this->impl;
    if (@available(iOS 26.0, macOS 26.0, *)) {
        @try {
            const auto begin = std::chrono::steady_clock::now();
            const std::uint64_t frame = ++state.frames;
            const bool detailed = frame <= kDetailedFrames;
            const bool queueSignal = state.mode == Mode::Metal4;
            std::uint64_t observed = state.sharedEvent.signaledValue;
            const auto runMetal4 = [&](Outcome& outcome, std::chrono::milliseconds& budget) {
                id<MTL4CommandQueue> queue = state.queue;
                id<MTL4FXSpatialScaler> scaler = state.scaler4;
                if (queue == nil || scaler == nil) {
                    outcome.failure = "the Metal 4 queue or scaler is gone";
                    outcome.verdict = "a Metal 4 object could not be kept";
                    return false;
                }
                if (!Reached(state.sharedEvent, readyValue, observed)) {
                    outcome.notOurs = true;
                    outcome.status = "timeout before the encode";
                    outcome.failure = "MoltenVK did not signal the ready value";
                    outcome.verdict = "the presentation submit itself did not finish in time, which is not a MetalFX problem";
                    return false;
                }
                outcome.ready = true;
                outcome.readyMicros = MicrosSince(begin);
                NSError* error = nil;
                id<MTL4CommandAllocator> allocator = state.allocator;
                if (allocator != nil && state.allocatorDone) {
                    [allocator reset];
                } else {
                    allocator = [state.metalDevice newCommandAllocatorWithDescriptor:[MTL4CommandAllocatorDescriptor new] error:&error];
                }
                if (allocator == nil) {
                    Describe(error, outcome);
                    outcome.failure = "the device makes no Metal 4 command allocator";
                    outcome.verdict = "a Metal 4 object could not be made";
                    return false;
                }
                state.allocator = allocator;
                state.allocatorDone = false;
                id<MTL4CommandBuffer> commandBuffer = [state.metalDevice newCommandBuffer];
                if (commandBuffer == nil) {
                    outcome.failure = "the device makes no Metal 4 command buffer";
                    outcome.verdict = "a Metal 4 object could not be made";
                    return false;
                }
                [commandBuffer beginCommandBufferWithAllocator:allocator];
                scaler.colorTexture = state.source;
                scaler.inputContentWidth = state.contentWidth;
                scaler.inputContentHeight = state.contentHeight;
                scaler.outputTexture = state.target;
                [scaler encodeToCommandBuffer:commandBuffer];
                [commandBuffer endCommandBuffer];
                MTL4CommitOptions* options = [MTL4CommitOptions new];
                if (options == nil) {
                    outcome.failure = "the device makes no Metal 4 commit options";
                    outcome.verdict = "a Metal 4 object could not be made";
                    return false;
                }
                const std::shared_ptr<Completion> completion = std::make_shared<Completion>();
                [options addFeedbackHandler:^(id<MTL4CommitFeedback> feedback) {
                    std::lock_guard<std::mutex> lock(completion->mutex);
                    completion->gpuEnd = feedback.GPUEndTime;
                    completion->error = feedback.error;
                    completion->finished = true;
                    completion->changed.notify_all();
                }];
                id<MTL4CommandBuffer> buffers[] = {commandBuffer};
                [queue commit:buffers count:1 options:options];
                if (queueSignal) [queue signalEvent:state.sharedEvent value:doneValue];
                budget = kCompletionBudget;
                const bool arrived = Await(completion, budget);
                state.allocatorDone = arrived && completion->error == nil;
                if (arrived) Collect(completion, outcome);
                observed = state.sharedEvent.signaledValue;
                outcome.queueRaised = observed >= doneValue;
                if (!arrived) {
                    outcome.status = "timeout";
                    outcome.failure = outcome.queueRaised ? "the Metal 4 queue raised the shared event but its commit feedback never came" : "the Metal 4 command buffer neither completed nor reported an error within its budget";
                    outcome.verdict = outcome.queueRaised ? "the queue raised the shared event, so B1a is ruled out for this frame; whether the scaler finished is unproven because the commit feedback channel stayed silent"
                        : "B1b likely (not proven): nothing raised the shared event and no feedback came, so the Metal 4 command buffer most likely never finished";
                    return false;
                }
                if (completion->error != nil) {
                    outcome.status = "error";
                    outcome.failure = "the Metal 4 command buffer failed";
                    outcome.verdict = "B1b confirmed: the Metal 4 command buffer ended with an error, so the event handshake is not to blame";
                    return false;
                }
                if (completion->gpuEnd <= 0.0) {
                    outcome.status = "feedback without a GPU end time";
                    outcome.failure = "the Metal 4 commit feedback carried no GPU end time, so completion is unproven";
                    outcome.verdict = "the commit feedback is not a completion notice on this system; treat Metal 4 as unproven";
                    return false;
                }
                outcome.status = "completed";
                return true;
            };
            const auto runClassic = [&](Outcome& outcome) {
                id<MTLFXSpatialScaler> scaler = state.scaler3;
                id<MTLCommandQueue> queue = state.classicQueue;
                if (scaler == nil || queue == nil) {
                    outcome.failure = "the Metal 3 scaler or MoltenVK's presentation queue is gone";
                    outcome.verdict = "a Metal 3 object could not be kept";
                    return false;
                }
                id<MTLCommandBuffer> commandBuffer = [queue commandBuffer];
                if (commandBuffer == nil) {
                    outcome.failure = "MoltenVK's presentation queue makes no command buffer";
                    outcome.verdict = "a Metal 3 object could not be made";
                    return false;
                }
                scaler.colorTexture = state.source;
                scaler.inputContentWidth = state.contentWidth;
                scaler.inputContentHeight = state.contentHeight;
                scaler.outputTexture = state.target;
                [scaler encodeToCommandBuffer:commandBuffer];
                const std::shared_ptr<Completion> completion = std::make_shared<Completion>();
                [commandBuffer addCompletedHandler:^(id<MTLCommandBuffer> buffer) {
                    std::lock_guard<std::mutex> lock(completion->mutex);
                    completion->status = static_cast<long>(buffer.status);
                    completion->gpuEnd = buffer.GPUEndTime;
                    completion->error = buffer.error;
                    completion->finished = true;
                    completion->changed.notify_all();
                }];
                outcome.ready = true;
                [commandBuffer commit];
                const bool arrived = Await(completion, kCompletionBudget);
                if (arrived) Collect(completion, outcome);
                else outcome.status = "timeout";
                observed = state.sharedEvent.signaledValue;
                if (!arrived) {
                    outcome.failure = "the Metal 3 command buffer did not complete within its budget";
                    outcome.verdict = "the scaler did not finish on MoltenVK's queue; the present queued behind it will time out the same way";
                    return false;
                }
                if (completion->status != static_cast<long>(MTLCommandBufferStatusCompleted)) {
                    outcome.failure = "the Metal 3 command buffer failed";
                    outcome.verdict = "the Metal 3 scaler rejected this work or the GPU refused it, which would hit Metal 4 the same way";
                    return false;
                }
                return true;
            };
            const unsigned order[] = {kMetal4, kClassic};
            for (const unsigned bit : order) {
                if ((state.usable & bit) == 0) continue;
                const bool metal4 = bit == kMetal4;
                const char* path = metal4 ? "Metal 4" : "Metal 3";
                Outcome outcome;
                std::chrono::milliseconds budget = kCompletionBudget;
                const bool ok = metal4 ? runMetal4(outcome, budget) : runClassic(outcome);
                if (ok) {
                    if (metal4) ++state.byMetal4;
                    else ++state.byClassic;
                    ++state.scaled;
                    const long total = MicrosSince(begin);
                    state.lastMs = static_cast<double>(total) / 1000.0;
                    if (state.sharedEvent.signaledValue < doneValue) state.sharedEvent.signaledValue = doneValue;
                    if (detailed) {
                        if (metal4) {
                            std::fprintf(stderr, "[present] MetalFX frame %llu: path Metal 4, ready reached on the CPU after %ld us, done %ld us later, status completed, error nil, %ld us in total%s\n",
                                static_cast<unsigned long long>(frame), outcome.readyMicros, total - outcome.readyMicros, total,
                                queueSignal && !outcome.queueRaised ? "; the Metal 4 queue's signalEvent did not raise MoltenVK's shared event (B1a confirmed), the CPU raised it" : "");
                        } else {
                            std::fprintf(stderr, "[present] MetalFX frame %llu: path Metal 3, ready implied by the order of MoltenVK's presentation queue, done %ld us into the frame, status completed, error nil, %ld us in total\n",
                                static_cast<unsigned long long>(frame), total, total);
                        }
                    } else if (state.scaled % kSteadyFrames == 0) {
                        std::fprintf(stderr, "[present] MetalFX still scaling: frame %llu, %llu frames scaled (Metal 4 %llu, Metal 3 %llu), %llu frames handed to FSR by the per-frame checks, %llu attempts failed, last MetalFX submit %.2f ms, path %s\n",
                            static_cast<unsigned long long>(frame), static_cast<unsigned long long>(state.scaled), static_cast<unsigned long long>(state.byMetal4), static_cast<unsigned long long>(state.byClassic),
                            static_cast<unsigned long long>(state.passed), static_cast<unsigned long long>(state.failed), state.lastMs, path);
                    }
                    std::fflush(stderr);
                    return true;
                }
                ++state.failed;
                std::fprintf(stderr, "[present] MetalFX frame %llu: path %s, ready %s, status %s, error %s, %ld us in total\n", static_cast<unsigned long long>(frame), path,
                    outcome.ready ? "observed on the CPU after the submit" : metal4 ? "not reached" : "implied by the order of MoltenVK's presentation queue", outcome.status, outcome.error, MicrosSince(begin));
                std::fprintf(stderr, "[present] MetalFX verdict (path %s, frame %llu): %s; failure: %s; the presentation timeline semaphore is at %llu, this frame asked for ready %llu and done %llu, the budget was %lld ms\n", path,
                    static_cast<unsigned long long>(frame), outcome.verdict, outcome.failure, static_cast<unsigned long long>(observed), static_cast<unsigned long long>(readyValue),
                    static_cast<unsigned long long>(doneValue), static_cast<long long>(budget.count()));
                std::fflush(stderr);
                if (outcome.notOurs) {
                    if ((state.usable & kClassic) != 0) continue;
                    return false;
                }
                if (metal4) state.metal4Dead = true;
                else state.classicDead = true;
                const bool metal4Left = state.metal4Alive() && (state.usable & kMetal4) != 0;
                const bool classicLeft = state.classicAlive() && (state.usable & kClassic) != 0;
                if (!metal4Left && !classicLeft) {
                    const bool elsewhere = state.metal4Alive() || state.classicAlive();
                    available = elsewhere;
                    if (!elsewhere) reason = "MetalFX gave up during this run; every frame uses FSR";
                    std::fprintf(stderr, "[present] MetalFX gives up (path %s, frame %llu): %s\n", path, static_cast<unsigned long long>(frame),
                        elsewhere ? "no path is left for these sizes, so frames of these sizes use FSR from this one on" : "no path is left, so every frame from this one on uses FSR");
                } else if (classicLeft) {
                    std::fprintf(stderr, "[present] MetalFX moves on (path %s, frame %llu): the same frame goes to the Metal 3 scaler\n", path, static_cast<unsigned long long>(frame));
                }
                std::fflush(stderr);
            }
            return false;
        } @catch (NSException* exception) {
            available = false;
            reason = "MetalFX raised an Objective-C exception; every frame uses FSR";
            std::fprintf(stderr, "[present] MetalFX gives up (an Objective-C exception, %s %s); every frame from this one on uses FSR\n", exception.name.UTF8String ?: "?", exception.reason.UTF8String ?: "");
            std::fflush(stderr);
            return false;
        }
    }
    return false;
}

void MetalFxUpscaler::Invalidate() noexcept {
    if (!impl) return;
    @try {
        impl->textures.clear();
    } @catch (NSException*) {
    }
}

}
