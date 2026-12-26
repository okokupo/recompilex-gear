#!/usr/bin/env bash
set -euo pipefail
mvk=$1
out=$2
work=$3
cd "$(dirname "$0")"
app="$work/Payload/MeshProbe.app"
lib="$out/first/libMoltenVK.dylib"
mkdir -p "$app/Frameworks"
cp "$lib" "$app/Frameworks/"
shasum -a 256 "$lib" | awk '{print $1}' > "$app/library.sha256"
if [ -n "${4:-}" ]; then
    cp "$4"/*.spv "$app/"
    (cd "$app" && shasum -a 256 -c "$4/shaders.sha256")
else
    ./shaders.sh "$app"
fi
python3 - "$app/Info.plist" <<'PY'
import plistlib, sys
with open(sys.argv[1], 'wb') as f:
    plistlib.dump(dict(CFBundleIdentifier='org.rxprobe.mesh.r28', CFBundleDisplayName='Mesh Probe r28',
        CFBundleName='MeshProbe', CFBundleExecutable='MeshProbe', CFBundleVersion='28',
        CFBundleShortVersionString='1.0', CFBundlePackageType='APPL', CFBundleInfoDictionaryVersion='6.0',
        CFBundleSupportedPlatforms=['iPhoneOS'], MinimumOSVersion='16.0', UIDeviceFamily=[1,2],
        LSRequiresIPhoneOS=True, UIFileSharingEnabled=True, LSSupportsOpeningDocumentsInPlace=True,
        UILaunchScreen={}, UIRequiresFullScreen=True), f)
PY
plutil -lint "$app/Info.plist"
include="$mvk/External/Vulkan-Headers/include"
test -f "$include/vulkan/vulkan.h"
test "$(otool -D "$lib" | tail -1)" = '@rpath/libMoltenVK.dylib'
sdk=$(xcrun --sdk iphoneos --show-sdk-path)
xcrun --sdk iphoneos clang++ -std=c++17 -fobjc-arc -target arm64-apple-ios16.0 -isysroot "$sdk" \
    -I"$include" -O1 Main.mm Probe.cpp -framework UIKit -framework Foundation "$lib" \
    -Wl,-rpath,@executable_path/Frameworks -o "$app/MeshProbe"
otool -L "$app/MeshProbe" | tee "$out/probe-link.txt"
grep -F '@rpath/libMoltenVK.dylib' "$out/probe-link.txt"
cmp "$lib" "$app/Frameworks/libMoltenVK.dylib"
(cd "$work" && /usr/bin/zip -q -r "$out/MeshProbe-r28.ipa" Payload)
unzip -tq "$out/MeshProbe-r28.ipa"
shasum -a 256 "$out/MeshProbe-r28.ipa"
