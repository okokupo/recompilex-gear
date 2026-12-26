#!/usr/bin/env bash
set -euo pipefail
out=$1
mkdir -p "$out"
cd "$(dirname "$0")"
compile() {
    local stage=$1 name=$2
    shift 2
    glslangValidator -V --target-env vulkan1.1 --target-env spirv1.4 "$@" "triangle.$stage" -o "$out/$name.spv"
    if command -v spirv-val >/dev/null; then spirv-val --target-env vulkan1.1spv1.4 "$out/$name.spv"; fi
}
compile vert vertex
compile frag fragment -DWIDE=0
compile frag wide -DWIDE=1
compile mesh basic -DCAP=3 -DSHARED=0 -DBARY=0 -DWIDE=0
compile mesh shared -DCAP=3 -DSHARED=1 -DBARY=0 -DWIDE=0
compile mesh bary -DCAP=3 -DSHARED=0 -DBARY=1 -DWIDE=0
for n in 32 128 192 256; do
    compile mesh "cap$n" -DCAP="$n" -DSHARED=0 -DBARY=1 -DWIDE=1
done
