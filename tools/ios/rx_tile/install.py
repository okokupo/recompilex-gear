import sys
from pathlib import Path
from inject import prepare

here=Path(__file__).resolve().parent
base=Path(sys.argv[1])/'MoltenVK/MoltenVK'
changes={}
def local(name):
    return (here/name).read_text().rstrip()
def edit(file, old, new):
    path=base/file
    src=changes.get(path,path.read_text())
    if src.count(old)!=1: raise ValueError(f'{file} changed around {old!r}')
    changes[path]=src.replace(old,new)

dev='GPUObjects/MVKDevice.h'
anchor='~MVKDevice() override;'
edit(dev,anchor,anchor+'''
    id<MTLComputePipelineState> rxGetTilePipeline(uint32_t kind);
''')
anchor='std::mutex _rezLock;'
edit(dev,anchor,anchor+'''
    std::once_flag _rxLibraryOnce, _rxOnce[4];
    id<MTLLibrary> _rxLibrary = nil;
    id<MTLComputePipelineState> _rxPipelines[4] = {};
''')
anchor='if (_commandResourceFactory) { _commandResourceFactory->destroy(); }'
edit('GPUObjects/MVKDevice.mm',anchor,anchor+'''
    for (auto p : _rxPipelines) { [p release]; }
    [_rxLibrary release];''')
anchor='inline bool isDedicatedAllocation() { return _isDedicated; }'
edit('GPUObjects/MVKDeviceMemory.h',anchor,anchor+'''
    bool rxHostImport() const { return _isHostMemImported; }''')
anchor='uint32_t getPackedSwizzle() { return _planes.empty() ? 0 : _planes[0]->getPackedSwizzle(); }'
edit('GPUObjects/MVKImage.h',anchor,'''bool rxNativeSwizzle() { return _planes.empty() || _planes[0]->_useNativeSwizzle; }
    '''+anchor)
anchor='bool getIsLinear() { return _isLinear; }'
edit('GPUObjects/MVKImage.h',anchor,anchor+'''
    MVKDeviceMemory* rxSingleMemory() {
        auto* b=getMemoryBindingCount()==1 ? getMemoryBinding(0) : nullptr;
        return b ? b->getDeviceMemory() : nullptr;
    }''')
anchor='uint32_t getCommandCount() { return _commandCount; }'
edit('Commands/MVKCommandBuffer.h',anchor,anchor+'\n    bool rxCanRecord() const { return _canAcceptCommands; }')
anchor='MVK_CMD_TYPE_POOL(Dispatch)\n'
edit('Commands/MVKCommandTypePools.def',anchor,anchor+'MVK_CMD_TYPE_POOL(RxTile)\n')
anchor='class MVKCmdDispatch : public MVKCommand {'
edit('Commands/MVKCmdDispatch.h',anchor,local('cmd.hpp')+'\n\n'+anchor)
shader=local('Tile.metal').replace('#include "r64.inc"',local('r64.inc'))
code=local('cmd.mm').replace('@SOURCE@',shader)
anchor='#include "mvk_datatypes.hpp"'
edit('Commands/MVKCmdDispatch.mm',anchor,anchor+'\n\n'+code+'\n')
anchor='PFN_vkVoidFunction func = mvkDev->getProcAddr(pName);'
edit('Vulkan/vulkan.mm',anchor,'''PFN_vkVoidFunction func = !__builtin_strcmp(pName, "vkCmdRxTileV1MVK")
        ? reinterpret_cast<PFN_vkVoidFunction>(&MVKCmdRxTile::record)
        : mvkDev->getProcAddr(pName);''')
image=base/'GPUObjects/MVKImage.mm'
changes[image]=prepare(image.read_bytes())
for path,text in changes.items(): path.write_text(text)
