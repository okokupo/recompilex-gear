#define VK_USE_PLATFORM_METAL_EXT
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <MetalFX/MetalFX.h>

#include "prx/libSceAgcDriver/Execution/include/MetalFxUpscaler.hpp"
#include <vulkan/vulkan_metal.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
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

constexpr ScalerKey kProbeKey{1920, 1080, 2560, 1440};
constexpr std::chrono::milliseconds kCompletionBudget{3000};
constexpr std::chrono::microseconds kCompletionPoll{250};

bool Reached(id<MTLSharedEvent> event, std::uint64_t value, std::uint64_t& observed) noexcept {
    const auto deadline = std::chrono::steady_clock::now() + kCompletionBudget;
    for (;;) {
        observed = event.signaledValue;
        if (observed >= value) return true;
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(kCompletionPoll);
    }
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
    id scaler = nil;
    id allocator = nil;
    ScalerKey scalerKey{};
    std::uint64_t allocatorRetired = 0;
    std::map<ScalerKey, bool> refused;
    std::map<VkImage, id<MTLTexture>> textures;
    id<MTLTexture> source = nil;
    id<MTLTexture> target = nil;
    std::uint32_t contentWidth = 0;
    std::uint32_t contentHeight = 0;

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
        if (!upscaler->support.metal4Scaler) return fail("this GPU has no Metal 4 spatial scaler");
        NSError* error = nil;
        state.compiler = [state.metalDevice newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:&error];
        if (state.compiler == nil) return fail("no Metal 4 compiler");
        upscaler->support.compiler = true;
        state.queue = [state.metalDevice newMTL4CommandQueueWithDescriptor:[MTL4CommandQueueDescriptor new] error:&error];
        if (state.queue == nil) return fail("no Metal 4 command queue");
        upscaler->support.queue = true;
        upscaler->status = "ready without a spatial scaler";
        id<MTL4FXSpatialScaler> scaler = [ScalerDescriptor(kProbeKey) newSpatialScalerWithDevice:state.metalDevice compiler:state.compiler];
        if (scaler == nil) {
            if (exported) upscaler->reason = "the device makes no Metal 4 spatial scaler";
            return upscaler;
        }
        state.scaler = scaler;
        state.scalerKey = kProbeKey;
        upscaler->support.scaler = true;
        upscaler->support.colorTextureUsage = static_cast<std::uint32_t>(scaler.colorTextureUsage);
        upscaler->support.outputTextureUsage = static_cast<std::uint32_t>(scaler.outputTextureUsage);
        upscaler->status = "ready";
        if (!exported) return upscaler;
        upscaler->available = true;
        upscaler->reason = "Metal 4 spatial scaler ready on a private Metal 4 queue";
    }
    return upscaler;
}

bool MetalFxUpscaler::Select(VkImage stage, std::uint32_t contentWidth, std::uint32_t contentHeight, VkImage destination, std::uint32_t outputWidth, std::uint32_t outputHeight) noexcept {
    if (!available) return false;
    auto& state = *this->impl;
    @try {
        state.source = state.texture(stage);
        state.target = state.texture(destination);
        if (state.source == nil || state.target == nil) return false;
        if (state.source.pixelFormat != MTLPixelFormatBGRA8Unorm || state.target.pixelFormat != MTLPixelFormatBGRA8Unorm) return false;
        if (state.source.width < static_cast<NSInteger>(contentWidth) || state.source.height < static_cast<NSInteger>(contentHeight)) return false;
        if (state.target.width != static_cast<NSInteger>(outputWidth) || state.target.height != static_cast<NSInteger>(outputHeight)) return false;
        ScalerKey key{static_cast<std::uint32_t>(state.source.width), static_cast<std::uint32_t>(state.source.height), outputWidth, outputHeight};
        if (@available(iOS 26.0, macOS 26.0, *)) {
            id<MTL4FXSpatialScaler> scaler = state.scaler;
            if (scaler == nil || state.scalerKey < key || key < state.scalerKey) {
                if (state.refused.find(key) != state.refused.end()) return false;
                id<MTL4FXSpatialScaler> created = [ScalerDescriptor(key) newSpatialScalerWithDevice:state.metalDevice compiler:state.compiler];
                if (created == nil) {
                    state.refused[key] = true;
                    std::fprintf(stderr, "[present] MetalFX refused a %ux%u to %ux%u scaler; those sizes use FSR\n", key.inputWidth, key.inputHeight, key.outputWidth, key.outputHeight);
                    return false;
                }
                state.scaler = created;
                state.scalerKey = key;
                scaler = created;
            }
            if ((state.source.usage & scaler.colorTextureUsage) != scaler.colorTextureUsage) return false;
            if ((state.target.usage & scaler.outputTextureUsage) != scaler.outputTextureUsage) return false;
        } else {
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
            id<MTL4CommandQueue> queue = state.queue;
            id<MTL4FXSpatialScaler> scaler = state.scaler;
            if (queue == nil || scaler == nil) return false;
            std::uint64_t observed = 0;
            const auto giveUp = [&](const char* why) {
                available = false;
                reason = why;
                std::fprintf(stderr, "[present] MetalFX gives up (%s): the presentation timeline semaphore is at %llu, this frame asked for ready %llu and done %llu; the budget was %lld ms; every frame from this one on uses FSR\n", why, static_cast<unsigned long long>(observed), static_cast<unsigned long long>(readyValue), static_cast<unsigned long long>(doneValue), static_cast<long long>(kCompletionBudget.count()));
                std::fflush(stderr);
                return false;
            };
            if (!Reached(state.sharedEvent, readyValue, observed)) return giveUp("MoltenVK did not signal the ready value");
            NSError* error = nil;
            id<MTL4CommandAllocator> allocator = state.allocator;
            if (allocator != nil && state.sharedEvent.signaledValue >= state.allocatorRetired) {
                [allocator reset];
            } else {
                allocator = [state.metalDevice newCommandAllocatorWithDescriptor:[MTL4CommandAllocatorDescriptor new] error:&error];
                if (allocator == nil) return false;
            }
            state.allocator = allocator;
            state.allocatorRetired = doneValue;
            id<MTL4CommandBuffer> commandBuffer = [state.metalDevice newCommandBuffer];
            if (commandBuffer == nil) return false;
            [commandBuffer beginCommandBufferWithAllocator:allocator];
            scaler.colorTexture = state.source;
            scaler.inputContentWidth = state.contentWidth;
            scaler.inputContentHeight = state.contentHeight;
            scaler.outputTexture = state.target;
            [scaler encodeToCommandBuffer:commandBuffer];
            [commandBuffer endCommandBuffer];
            id<MTL4CommandBuffer> buffers[] = {commandBuffer};
            [queue commit:buffers count:1];
            [queue signalEvent:state.sharedEvent value:doneValue];
            if (!Reached(state.sharedEvent, doneValue, observed)) return giveUp("the Metal 4 queue did not signal the done value");
            return true;
        } @catch (NSException*) {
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
