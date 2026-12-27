# recompiler

## add Large executable conversion scalability

- [Large-executable translation](../../../core/recompiler/src/Translator.cpp) (recompiler) - PRAGMATA translated on device (32,036,061 instructions, 5.90 GB source), but native compilation stopped after 12/93 objects without a terminal marker. Cause unknown; embedded LLVM 18 and iPhone compilation remain unvalidated. Host tests cover weighted 8 MiB whole-function units, compact hidden declarations and per-object compiler options. Admission starts serially; 5/7 GiB headroom thresholds allow up to three jobs, with complex units and assembly exclusive. Twice pending source bytes plus 1 GiB cannot guarantee compiler, cache or linker space. Source is removed only after the ARM64 Mach-O object cache and digest are verified. See [limits](../RECOMPILER.md#large-executable-translation-and-current-limits). Closes when integrated device compilation and linking show full coverage and recoverable verified objects.
