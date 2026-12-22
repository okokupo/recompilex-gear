# EOSSDK-PS5-Shipping

## add Functional

- [Exports](../../../core/libs/prx/EOSSDK-PS5-Shipping/Export.cpp): the 302 functions a title imports from the SDK's C API answer as a platform that initialized without a connection. `EOS_Initialize` and `EOS_Shutdown` succeed, `EOS_Platform_Create` and the `EOS_Platform_Get*Interface` functions return non-null opaque handles, `EOS_Platform_Tick` and the releases do nothing, every synchronous request returns `EOS_NoConnection` (1), counts and ids are 0, notifications are `EOS_INVALID_NOTIFICATIONID`, and device and file-transfer handles are null. The 60 void asynchronous functions that take a callback never invoke it, so a caller waiting for one waits forever; their result structs are not laid out. Measured against no console. Closes when: the SDK's structs and a PS5 capture of an offline start exist.

# THQGDSCore_Prospero_Release

## add Functional

- [Exports](../../../core/libs/prx/THQGDSCore_Prospero_Release/Export.cpp): a title ships this module and imports 14 functions whose names are in no public list; by their call sites they build strings for its logger (int, 64-bit, float and float-pair to text, a hash to a channel name, and the emit call), at guest 0x4642110-0x4645710. Signatures and behavior are unknown, so the library exports only a throwing import-resolution placeholder and the iOS game link stops the title on the first of the 14 it calls. Closes when: the module's export names are recovered from its own file.
