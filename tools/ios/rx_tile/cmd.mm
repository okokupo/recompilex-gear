#include "MVKImage.h"
#include <cstdio>

id<MTLComputePipelineState> MVKDevice::rxGetTilePipeline(uint32_t kind) {
    std::call_once(_rxLibraryOnce,[this] {
        @autoreleasepool {
            NSError* err=nil;
            NSString* src=[NSString stringWithUTF8String:R"rxmsl(@SOURCE@)rxmsl"];
            auto dev=getPhysicalDevice()->getMTLDevice();
            _rxLibrary=[dev newLibraryWithSource:src options:nil error:&err];
            if (!_rxLibrary) NSLog(@"[rx-tile] library failed %@",err);
        }
    });
    if (!_rxLibrary) return nil;
    std::call_once(_rxOnce[kind],[this,kind] {
        @autoreleasepool {
            NSString* names[]={@"rxUnpack",@"rxPack",@"rxToImage",@"rxFromImage"};
            NSError* err=nil;
            auto fn=[_rxLibrary newFunctionWithName:names[kind]];
            if (!fn) return;
            auto dev=getPhysicalDevice()->getMTLDevice();
            _rxPipelines[kind]=[dev newComputePipelineStateWithFunction:fn error:&err];
            [fn release];
            if (!_rxPipelines[kind]) NSLog(@"[rx-tile] pipeline failed %@",err);
        }
    });
    return _rxPipelines[kind];
}

static bool rxTileRange(uint64_t base, uint64_t delta, uint64_t required, uint64_t length) {
    return base<=length && delta<=length-base && required<=length-base-delta && !((base+delta)&255);
}

static bool rxResolveBuffer(MVKDevice* dev, MVKBuffer* buf, VkDeviceSize& off,
                            VkDeviceSize size, id<MTLBuffer>& out) {
    if (!buf || buf->getDevice()!=dev || !buf->getDeviceMemory() ||
        !rxTileRange(0,off,size,buf->getByteCount())) return false;
    out=buf->getMTLBuffer();
    auto base=buf->getMTLBufferOffset();
    if (!out || out.device!=dev->getPhysicalDevice()->getMTLDevice() ||
        !rxTileRange(base,off,size,out.length)) return false;
    off+=base;
    return true;
}

VkBool32 VKAPI_CALL MVKCmdRxTile::record(VkCommandBuffer cb, VkBuffer tiled, VkDeviceSize off,
    VkBuffer linear, VkDeviceSize lo, VkImageView image, uint32_t w, uint32_t h, uint32_t pitch,
    uint32_t blocks, uint32_t layer, uint32_t mask, uint32_t kind) {
    if (!cb || !tiled || !w || !h || w>16384 || h>16384 || blocks<(w+127)/128 || blocks>256 ||
        kind>3 || layer>=256 || mask>=65536 || (mask&3) ||
        (kind<2 ? (!linear || image || pitch<w) : (!image || linear || lo))) return VK_FALSE;
    auto* cmd=MVKCommandBuffer::getMVKCommandBuffer(cb);
    if (!cmd || !cmd->rxCanRecord()) return VK_FALSE;
    auto* dev=cmd->getDevice();
    auto* t=(MVKBuffer*)tiled;
    RxTileArgs a={{w,h,pitch,blocks,layer,mask},nil,nil,nil,nil,off,lo};
    const uint64_t size=uint64_t(blocks)*((h+127)/128)*65536;
    if (!rxResolveBuffer(dev,t,a.to,size,a.tiled)) return VK_FALSE;
    if (kind<2) {
        auto* l=(MVKBuffer*)linear;
        const uint64_t span=(uint64_t(pitch)*(h-1)+w)*4;
        if (span>UINT32_MAX || !rxResolveBuffer(dev,l,a.lo,span,a.linear) ||
            a.tiled==a.linear || t->getDeviceMemory()==l->getDeviceMemory() ||
            (t->getDeviceMemory()->rxHostImport() && l->getDeviceMemory()->rxHostImport())) return VK_FALSE;
    } else {
        auto* v=(MVKImageView*)image;
        if (v->getDevice()!=dev || v->getPlaneCount()!=1 || v->getPackedSwizzle() || v->rxNativeSwizzle() ||
            v->getIs2dViewOf3d() || v->getMTLTextureType()!=MTLTextureType2D ||
            v->getMTLPixelFormat()!=MTLPixelFormatR32Uint || !v->getImage() ||
            v->getImage()->getIsAliasable() || v->getImage()->getIsCompressed()) return VK_FALSE;
        auto* mem=v->getImage()->rxSingleMemory();
        if (!mem || mem==t->getDeviceMemory() || mem->rxHostImport()) return VK_FALSE;
        a.image=v->getMTLTexture();
        const auto usage=kind==2 ? MTLTextureUsageShaderWrite : MTLTextureUsageShaderRead;
        if (!a.image || a.image.device!=a.tiled.device || a.image.textureType!=MTLTextureType2D ||
            a.image.pixelFormat!=MTLPixelFormatR32Uint || a.image.width!=w || a.image.height!=h ||
            a.image.sampleCount!=1 || a.image.buffer || !(a.image.usage & usage)) return VK_FALSE;
    }
    a.pipeline=dev->rxGetTilePipeline(kind);
    if (!a.pipeline || a.pipeline.maxTotalThreadsPerThreadgroup<64) return VK_FALSE;
    auto* op=cmd->getCommandPool()->_cmdRxTilePool.acquireObject();
    op->_args=a;
    cmd->addCommand(op);
    return VK_TRUE;
}

void MVKCmdRxTile::encode(MVKCommandEncoder* cmd) {
    auto enc=cmd->getMTLComputeEncoder(kMVKCommandUseDispatch);
    auto& s=cmd->getMtlCompute();
    s.bindPipeline(enc,_args.pipeline);
    s.bindBuffer(enc,_args.tiled,_args.to,0);
    if (_args.image) s.bindTexture(enc,_args.image,0);
    else s.bindBuffer(enc,_args.linear,_args.lo,1);
    s.bindStructBytes(enc,&_args.grid,2);
    [enc dispatchThreadgroups:MTLSizeMake((_args.grid.w+7)/8,(_args.grid.h+7)/8,1)
        threadsPerThreadgroup:MTLSizeMake(8,8,1)];
}
