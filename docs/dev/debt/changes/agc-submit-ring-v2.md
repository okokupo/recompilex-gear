# libSceAgcDriver

## add Functional

- [Submit ring, second version](../../../core/libs/prx/libSceAgcDriver/Graphics/include/SubmitRing.hpp) (libSceAgcDriver) - on a device loss the ring also prints, for every `vkQueueSubmit`, whether a thread sat in `Recorder::finish(wait)` for it (`wait=1`), how long ago its completion was observed (`doneAge`), how (`how`: wait returned, timeline or fence read, fence, vkQueueWaitIdle, or flushed by a later batch, which a lost device releases without the work having run), every dispatch of a batch up to four, and the time since the driver first saw `VK_ERROR_DEVICE_LOST` (`sinceLost`). Reading `how=t` entries within milliseconds of `sinceLost` as released by the loss is inferred from a MoltenVK source copy, not measured on the device. Closes when: a device log names one batch `wait=1` or the newest `done=0`, and its `prog=` matches a `[pipecache] built compute` line.
