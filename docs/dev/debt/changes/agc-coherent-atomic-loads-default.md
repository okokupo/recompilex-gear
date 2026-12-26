# shader

## change [Coherent buffer loads]

- [Coherent buffer loads](../../../core/shader/recompiler/SpirvBackend/src/SpirvRuntimeBuffer.cpp) (shader recompiler) - a `glc` buffer load is a device-scope relaxed `OpAtomicLoad` on the coherent binding by default: the `Volatile` `OpLoad` it replaces is ignored by the RX 6750 XT Windows driver, whose ISA (`VK_KHR_pipeline_executable_properties`) keeps no load in a loop that waits for another workgroup's flag, so the loop never ends (in a retail title's scan) and the device is lost. `APS5_NO_COHERENT_ATOMIC_LOADS=1` restores the volatile loads; the [test](../../../core/libs/prx/libSceAgcDriver/tests/execution/CoherentAtomicLoads.cpp) runs both, and the shader cache source version keys on the choice. The default was turned on for a GPU hang on an Apple device without a measurement of the atomic loads' cost or of every supported driver (pending wider testing). Closes when: the atomic loads are measured on every supported driver.
