#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <MetalFX/MetalFX.h>

#include "prx/libSceAgcDriver/Execution/include/MetalFxUpscaler.hpp"

namespace AgcDriver {
namespace {

MTLFXSpatialScalerDescriptor* ProbeDescriptor() {
    MTLFXSpatialScalerDescriptor* descriptor = [MTLFXSpatialScalerDescriptor new];
    descriptor.inputWidth = 1920;
    descriptor.inputHeight = 1080;
    descriptor.outputWidth = 2560;
    descriptor.outputHeight = 1440;
    descriptor.colorTextureFormat = MTLPixelFormatBGRA8Unorm;
    descriptor.outputTextureFormat = MTLPixelFormatBGRA8Unorm;
    return descriptor;
}

}

struct MetalFxUpscaler::Impl {
    id<MTLDevice> device = nil;
    id<MTL4CommandQueue> queue = nil;
    id<MTL4Compiler> compiler = nil;
};

MetalFxUpscaler::MetalFxUpscaler() : impl(std::make_unique<Impl>()) {
    status = "the system is older than 26";
    if (@available(iOS 26.0, macOS 26.0, *)) {
        impl->device = MTLCreateSystemDefaultDevice();
        if (impl->device == nil) {
            status = "no Metal device";
            return;
        }
        support.metal3Scaler = [MTLFXSpatialScalerDescriptor supportsDevice:impl->device];
        support.metal4Scaler = [MTLFXSpatialScalerDescriptor supportsMetal4FX:impl->device];
        if (!support.metal4Scaler) {
            status = "this GPU has no Metal 4 spatial scaler";
            return;
        }
        NSError* error = nil;
        impl->compiler = [impl->device newCompilerWithDescriptor:[MTL4CompilerDescriptor new] error:&error];
        if (impl->compiler == nil) {
            status = "no Metal 4 compiler";
            return;
        }
        support.compiler = true;
        impl->queue = [impl->device newMTL4CommandQueueWithDescriptor:[MTL4CommandQueueDescriptor new] error:&error];
        if (impl->queue == nil) {
            status = "no Metal 4 command queue";
            return;
        }
        support.queue = true;
        status = "ready without a spatial scaler";
        id<MTL4FXSpatialScaler> scaler = [ProbeDescriptor() newSpatialScalerWithDevice:impl->device compiler:impl->compiler];
        if (scaler == nil) return;
        support.scaler = true;
        support.colorTextureUsage = scaler.colorTextureUsage;
        support.outputTextureUsage = scaler.outputTextureUsage;
        status = "ready";
    }
}

MetalFxUpscaler::~MetalFxUpscaler() = default;

}
