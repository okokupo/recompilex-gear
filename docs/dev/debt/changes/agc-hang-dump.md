# libSceAgcDriver

## add Functional

- [Device-lost shader dump](../../../core/libs/prx/libSceAgcDriver/Graphics/include/HangDump.hpp) (libSceAgcDriver) - on a device loss the translated SPIR-V and the guest words of the compute programs the submit ring named are written under `gpu-hang/<Unix seconds>/` of the game data directory (beside the launcher's `ShaderCache/<game>`, or `APS5_HANG_DUMP_DIR`), each with a `[gpu] hang-dump` line of its bytes and SHA-256, before the presenter terminates. The source is the dispatch cache at the time of the loss (a busy cache is not waited for, an evicted program is not dumped, the pipeline and module identity are not matched to the variant that ran, and the guest words are the cached shader words, not the bytes the hung dispatch read); nothing has been dumped from a device yet. Closes when: a device log shows the files and the dumped SPIR-V reproduces the hang.
