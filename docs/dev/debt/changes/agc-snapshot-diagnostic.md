# libSceAgcDriver

## add Functional

- [Snapshot collision evidence](../../../core/libs/prx/libSceAgcDriver/Graphics/include/SnapshotDiagnostic.hpp) (libSceAgcDriver) - a copied descriptor overlapping an immutable capture still fails. The first refusal reports its original intervals and workload without reading guest pages. Bounded mesh, wait and presentation observations include five-point image samples on eligible frames, not proof of correct rendering. `APS5_SNAPSHOT_DIAG=0` disables these diagnostics. Closes when: a device capture identifies the overlap and its writer and the matching regression passes without discarding incompatible captures.
- [Live snapshot comparison](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestBufferMemory.cpp) (libSceAgcDriver) - this fork intentionally retains the r32 live comparison on Apple by default, unlike upstream. It checks captured bytes against live guest memory at a CPU cost; private-copy admission alone does not check for later changes. `APS5_NO_SNAPSHOT_CHECK` disables only the live comparison. Closes when: device regressions demonstrate equivalent mismatch detection without the extra comparison.
