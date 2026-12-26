# libSceAgcDriver

## add Functional

- [Unsupported mesh draws skipped](../../../core/libs/prx/libSceAgcDriver/Execution/include/MeshPathPolicy.hpp) (libSceAgcDriver) - a draw on the geometry path is skipped, as a draw that writes nothing, when the host has no mesh shader (the released MoltenVK 1.4.2 has no `VK_EXT_mesh_shader`), with one `[gpu] mesh draw skipped` line per program pair instead of the exception the driver threw before; `APS5_NO_SKIP_UNSUPPORTED_MESH=1` throws again. The skipped draw may have written something a later pass reads (a visibility buffer, a depth prepass), so the picture can be missing or wrong where the game relied on it; nothing has been drawn on a device with the skip yet. Closes when: a device log shows the skipped pairs, the game reaches a steady frame with them skipped, and a host mesh shader (or `r.Nanite=0`) leaves none to skip.
