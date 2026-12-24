# libkernel

## add Functional

- [UE allocator](../../../core/libs/prx/libkernel/UeAllocator/UeAllocator.cpp) (libkernel) - the host FMallocBinned3 reached through `kUeInstallAddress` is verified by unit tests only, not on a console or a device: at run time the guest image is one readable and writable block, so the install cannot see its segments and instead checks that the vtable is readable, that no slot is empty and that the name getter references `Binned3` within its first 64 bytes; any mismatch stops the process with `rx: ue allocator: not installed`. The slots left to the guest (destructors, statistics, callbacks) read an object whose constructor never ran. `Malloc` and `Realloc` that cannot be served stop the process. Alignment, `Malloc(0)`, the freed rings, the reallocation rules and the slot entry points are ported from nxnative `dm/host/hle_uemalloc.c` at commit `c7c4b992b1e3de9364725d9d3d93e00f35da1ee8`, lines 63-69, 73-140, 141-160, 162-182 and 210-222.
