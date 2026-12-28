#include <metal_stdlib>
using namespace metal;
#include "r64.inc"

struct RxGrid { uint w,h,pitch,blocks,layer,mask; };
inline uint rxWord(uint2 p, constant RxGrid& g) {
    uint tile=(p.y>>7)*g.blocks+(p.x>>7);
    return (tile<<14) + ((rxR64Byte(p.x,p.y,g.layer)^g.mask)>>2);
}
kernel void rxUnpack(device const uint* tiled [[buffer(0)]], device uint* linear [[buffer(1)]],
                     constant RxGrid& g [[buffer(2)]], uint2 p [[thread_position_in_grid]]) {
    if (p.x<g.w && p.y<g.h) linear[p.y*g.pitch+p.x]=tiled[rxWord(p,g)];
}
kernel void rxPack(device uint* tiled [[buffer(0)]], device const uint* linear [[buffer(1)]],
                   constant RxGrid& g [[buffer(2)]], uint2 p [[thread_position_in_grid]]) {
    if (p.x<g.w && p.y<g.h) tiled[rxWord(p,g)]=linear[p.y*g.pitch+p.x];
}
kernel void rxToImage(device const uint* tiled [[buffer(0)]], texture2d<uint,access::write> image [[texture(0)]],
                      constant RxGrid& g [[buffer(2)]], uint2 p [[thread_position_in_grid]]) {
    if (p.x<g.w && p.y<g.h) image.write(uint4(tiled[rxWord(p,g)],0,0,1),p);
}
kernel void rxFromImage(device uint* tiled [[buffer(0)]], texture2d<uint,access::read> image [[texture(0)]],
                        constant RxGrid& g [[buffer(2)]], uint2 p [[thread_position_in_grid]]) {
    if (p.x<g.w && p.y<g.h) tiled[rxWord(p,g)]=image.read(p).x;
}
