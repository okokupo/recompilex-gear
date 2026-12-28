struct RxTileGrid { uint32_t w,h,pitch,blocks,layer,mask; };
static_assert(sizeof(RxTileGrid)==24, "RX grid ABI");
struct RxTileArgs {
    RxTileGrid grid;
    id<MTLBuffer> tiled, linear;
    id<MTLTexture> image;
    id<MTLComputePipelineState> pipeline;
    VkDeviceSize to,lo;
};
class MVKCmdRxTile : public MVKCommand {
public:
    static VkBool32 VKAPI_CALL record(VkCommandBuffer, VkBuffer, VkDeviceSize, VkBuffer,
        VkDeviceSize, VkImageView, uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);
    void encode(MVKCommandEncoder*) override;
protected:
    MVKCommandTypePool<MVKCommand>* getTypePool(MVKCommandPool*) override;
    RxTileArgs _args;
};
