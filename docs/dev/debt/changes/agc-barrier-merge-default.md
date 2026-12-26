# libSceAgcDriver

## add Functional

- [Barrier merging off by default](../../../core/libs/prx/libSceAgcDriver/Graphics/include/BarrierPolicy.hpp) (libSceAgcDriver) - redundant barriers are no longer merged and the barriers a previous one covered are no longer left out: every leading barrier is recorded, including the one before a compute dispatch. The default was turned off for a GPU hang on an Apple device whose submit ring showed only merged barriers, on the inference that a compute shader read data an omitted barrier had not made visible and then never left its loop; neither the inference nor the frame cost of the extra barriers is measured, and the merged path is only exercised by the [test](../../../core/libs/prx/libSceAgcDriver/tests/execution/MultisampledPassOrder.cpp) that asks for it with `APS5_MERGE_BARRIERS=1`. Closes when: the hang is reproduced with merging on and gone with it off, and the extra barriers are timed on every supported driver.
