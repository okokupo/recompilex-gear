#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -ne 2 ]; then
    echo "usage: $0 <output-directory> <work-directory>" >&2
    exit 2
fi

out=$(mkdir -p "$1" && cd "$1" && pwd)
work=$(mkdir -p "$2" && cd "$2" && pwd)
revision=b93bdef3e3a218a2a670c9a25f65682967ebdc85
mesh_outputs=$(cd "$(dirname "$0")" && pwd)/localize_mesh_outputs.py
cross_revision=6c09849fe88c48eaed08413aa022aaa136a3a057
cross_fixes_from=aa217aeb6c9f0ace7a0ab233b28807edf45eb165
cross_fixes_to=3220300a3da593cf46e45cecdee526b6d974e1d1
library="$out/libMoltenVK.dylib"
marker="$out/moltenvk.key"
log="$work/build.log"

key=$( { xcodebuild -version; xcrun --sdk iphoneos --show-sdk-version; cat "$0" "$mesh_outputs"; } | shasum -a 256 | awk '{ print $1 }')
if [ -f "$library" ] && [ -f "$marker" ] && [ "$(cat "$marker")" = "$key" ]; then
    echo "MoltenVK is up to date: $library" >&2
    printf '%s\n' "$library"
    exit 0
fi

fetch() {
    git -C "$1" cat-file -e "$2^{commit}" 2>/dev/null || git -C "$1" fetch -q --depth 1 origin "$2"
}

checkout() {
    if [ ! -d "$1/.git" ]; then
        [ ! -e "$1" ] || { echo "Expected a new work directory" >&2; exit 1; }
        git init -q "$1"
        git -C "$1" remote add origin "$2"
    fi
    fetch "$1" "$3"
    git -C "$1" checkout -q --detach "$3"
    test "$(git -C "$1" rev-parse HEAD)" = "$3"
}

[ ! -e "$marker" ] || { echo "Use a fresh output directory" >&2; exit 1; }
: > "$log"
checkout "$work/SPIRV-Cross" https://github.com/KhronosGroup/SPIRV-Cross.git "$cross_revision"
fetch "$work/SPIRV-Cross" "$cross_fixes_from"
fetch "$work/SPIRV-Cross" "$cross_fixes_to"
git -C "$work/SPIRV-Cross" diff "$cross_fixes_from" "$cross_fixes_to" -- '*.cpp' '*.hpp' > "$work/cross-fixes.patch"
patch_id() {
    local actual
    actual=$(git patch-id --stable < "$1" | awk '{print $1}')
    printf '%s %s\n' "$actual" "$1" >&2
    test "$actual" = "$2"
}
patch_id "$work/cross-fixes.patch" f31b959e69a33a52cf1730ee2c9d8acb7663c931
git -C "$work/SPIRV-Cross" apply --3way --whitespace=nowarn "$work/cross-fixes.patch"
python3 "$mesh_outputs" "$work/SPIRV-Cross"
checkout "$work/MoltenVK" https://github.com/KhronosGroup/MoltenVK.git "$revision"
base=a63d486387651b4e077174995ffc49125db22636
fetch "$work/MoltenVK" "$base"
git -C "$work/MoltenVK" diff "$base" "$revision" > "$work/mvk.patch"
patch_id "$work/mvk.patch" 68dcee69f0854a9695df8156591e0cec2112d0cd
python3 - "$work/MoltenVK/MoltenVK/MoltenVK/GPUObjects/MVKDevice.mm" <<'PYTHON'
import pathlib
import sys

path = pathlib.Path(sys.argv[1])
text = path.read_text(encoding="utf-8")
split = "(lim.maxComputeSharedMemorySize - sizeof(uint32_t[2]) - meshPrims * sizeof(uint32_t[4])) / 2;"
if text.count(split) != 1:
    sys.exit(f"{path} no longer splits the mesh memory as expected")
path.write_text(text.replace(split, "lim.maxComputeSharedMemorySize - sizeof(uint32_t[2]);"), encoding="utf-8")
PYTHON
[ "$(cat "$work/MoltenVK/ExternalRevisions/SPIRV-Cross_repo_revision")" = "$cross_revision" ] || { echo "MoltenVK $revision names another SPIRV-Cross revision" >&2; exit 1; }

git -C "$work/MoltenVK" diff > "$out/memory.patch"
git -C "$work/SPIRV-Cross" diff > "$out/localize.patch"
git -C "$work/SPIRV-Cross" diff --cached > "$out/applied.patch"
for patch in "$out"/*.patch "$work"/*.patch; do
    printf '%s ' "$(basename "$patch")"
    git patch-id --stable < "$patch"
done > "$out/patch-ids.txt"
echo "Building MoltenVK; its log is $log" >&2
[ ! -e "$work/MoltenVK/Package" ] || exit 1
if ! (cd "$work/MoltenVK" && env -u CC -u CXX -u CPP -u LD ./fetchDependencies --ios --spirv-cross-root "$work/SPIRV-Cross" && env -u CC -u CXX -u CPP -u LD make ios) >> "$log" 2>&1; then
    grep -nE "error:|fatal|FAILED" "$log" | head -40 >&2 || true
    tail -40 "$log" >&2
    echo "MoltenVK did not build; the full log is $log" >&2
    exit 1
fi

built=$(find "$work/MoltenVK/Package" -name libMoltenVK.dylib -path '*iOS*' ! -path '*imulator*' -type f | head -n 1)
if [ -z "$built" ]; then
    built=$(find "$work/MoltenVK/Package" -path '*dynamic*' -path '*ios-arm64/MoltenVK.framework/MoltenVK' -type f | head -n 1)
fi
[ -n "$built" ] || { echo "MoltenVK was built, but no device library was found under $work/MoltenVK/Package" >&2; exit 1; }
[ "$(lipo -archs "$built")" = arm64 ] || { echo "$built is not an arm64 library: $(lipo -archs "$built")" >&2; exit 1; }
vtool -show-build "$built" | grep -Eq 'platform (IOS|2)$' || { echo "$built is not an iOS device library" >&2; exit 1; }
for name in VK_EXT_mesh_shader vkCmdDrawMeshTasksEXT "gl_LocalInvocationIndex + (gl_LocalInvocationIndex & "; do
    LC_ALL=C grep -aqF "$name" "$built" || { echo "$built has no $name" >&2; exit 1; }
done
cp "$built" "$library.new"
install_name_tool -id @rpath/libMoltenVK.dylib "$library.new"
mv "$library.new" "$library"
printf '%s\n' "$key" > "$marker"
printf '%s\n' "$library"
