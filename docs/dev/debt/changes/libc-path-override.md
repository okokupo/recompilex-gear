# libc

## add Functional

- [Path overrides](../../../core/libs/prx/libc/src/General.cpp) (libc) - a guest path with an override provider (`AddPathOverride_nid_no_patch`) resolves to the host file the provider names before the host file of the path itself is looked at, so every stat, open and fopen of the path sees the same replacement; a provider that names nothing leaves the path alone. Only the Unreal command-line file of libkernel registers one. Closes when: a second user shows the override is worth keeping, or the Unreal command line no longer needs it.
