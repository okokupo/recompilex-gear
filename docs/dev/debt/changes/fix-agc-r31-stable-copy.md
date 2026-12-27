# libSceAgcDriver

## add Functional

- [Read-only descriptor and capture overlap](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestBufferMemory.cpp) (libSceAgcDriver) - repeatable reads are not atomic. An isolated descriptor of at most 1 MiB can use a private copy only when two whole reads match, its contained capture agrees at the exact offset and the upload still agrees after deferred writes. The limit bounds two simultaneous buffers. Rounding a descriptor to words cannot grant access to padding. Both original intervals remain in order for the immutable overlap check. Concurrent CPU stores can still go undetected through ABA or repeated identical torn reads; a detected mismatch still rejects the draw. Closes when: a writer-aware snapshot contract covers these copies and device tests verify that concurrent stores cannot expose mixed generations.
