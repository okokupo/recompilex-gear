# libSceAgcDriver

## add Functional

- [WaitMemory](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Synchronization/WaitMemory.cpp) (libSceAgcDriver) - The bounded long-wait probe can miss busy queues. A recorded label command is a candidate writer, not evidence that a store completed or was visible to another queue. The per-thread drain timings measure host elapsed time, not Metal execution or displayed frame rate. Closes when: a device trace correlates submitted writers, completed stores and observed values across both queues without perturbing the wait.
