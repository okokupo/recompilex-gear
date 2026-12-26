# libkernel

## add Functional

- [Nanite off in the Unreal command line](../../../core/libs/prx/libkernel/UeCommandLine/UeCommandLine.cpp) (libkernel) - the guest path `/app0/uecommandline.txt` resolves to a replacement file in the host temporary directory whose text is the original plus `-r.Nanite=0`, `-ini:Engine:[SystemSettings]:r.Nanite=0` and `-ini:Engine:[ConsoleVariables]:r.Nanite=0`, when the UE allocator installed an Unreal Engine 5 layout and neither APS5_UE_KEEP_NANITE nor APS5_UE_NO_NANITE_OVERRIDE opts out. For r29 the mesh capability is logged but does not affect injection; revisit after the Vulkan comparison.
