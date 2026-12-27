# recompiler

## add Functional

- [Interior branch targets](../../../core/recompiler/src/Translator.cpp) (recompiler) - Unlike upstream, discovery rejects a direct transfer into an instruction before producing output (I1). The emitter alone dispatches such a target without inventing a label. TranslationStreaming checks both contracts with the same image. Closes when: discovery and the runtime can prove that every such alternate entry has a translation.
