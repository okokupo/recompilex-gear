#!/usr/bin/env bash
set -euo pipefail
cd "$1"
lib=libMoltenVK.dylib
exec > >(tee verify.txt) 2>&1
set -x
xcodebuild -version
xcrun --sdk iphoneos --show-sdk-version
shasum -a 256 "$lib"
wc -c "$lib"
lipo -archs "$lib"
vtool -show-build "$lib"
otool -D "$lib"
otool -L "$lib"
nm -gUj "$lib" | LC_ALL=C sort -u > exports.txt
for suffix in EXT IndirectEXT IndirectCountEXT; do
    grep -Fx "_vkCmdDrawMeshTasks$suffix" exports.txt
done
nm -m "$lib" > symbols.txt
grep 'MTLMeshRenderPipelineDescriptor' symbols.txt
strings -a "$lib" > strings.txt
for selector in drawMeshThreadgroups: drawMeshThreadgroupsWithIndirectBuffer: newRenderPipelineStateWithMeshDescriptor:; do
    grep -F "$selector" strings.txt
done
cat patch-ids.txt
