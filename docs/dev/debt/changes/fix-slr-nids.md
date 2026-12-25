# EOSSDK-PS5-Shipping

## add Functional

- [Exports](../../../core/libs/prx/EOSSDK-PS5-Shipping/Export.cpp): the 302 functions a title imports from the SDK's C API answer as a platform that initialized without a connection. `EOS_Initialize` and `EOS_Shutdown` succeed, `EOS_Platform_Create` and the `EOS_Platform_Get*Interface` functions return non-null opaque handles, `EOS_Platform_Tick` and the releases do nothing, every synchronous request returns `EOS_NoConnection` (1), counts and ids are 0, notifications are `EOS_INVALID_NOTIFICATIONID`, and device and file-transfer handles are null. The 60 void asynchronous functions that take a callback never invoke it, so a caller waiting for one waits forever; their result structs are not laid out. Measured against no console. Closes when: the SDK's structs and a PS5 capture of an offline start exist.

# THQGDSCore_Prospero_Release

## add Functional

- [Exports](../../../core/libs/prx/THQGDSCore_Prospero_Release/Export.cpp): a title ships this module and imports 14 functions whose names are in no public list; their 383 call sites (guest 0x4642730-0x4646b9e) show a telemetry logger: an event query by hash and signature text, a context and a sequence query, int, 64-bit, float, byte and float-record builders, and the emit call. The signatures are read from those call sites only, and the functions answer as a module that was never initialized: nothing is written or sent and the context and sequence are 0; the event query answers 1, so each of the 29 event entries (0x4643c60-0x4644731) returns 0 at once, the status a filtered event gets, without asking for a context or running its formatter; with 0 they returned the undefined value the empty emit leaves in the return register. The wait loop at 0x46435c0 polls a byte the host never sets. Measured against no console. Closes when: the module's export names are recovered from its own file.
