#!/bin/bash
# The compiler the Linux release is built with: clang and lld 18 from LLVM's own release, into build/llvm (the Makefile uses
# it from there). Ubuntu 22.04's newest is 15, and runtime/simd_fp.h needs 17 or newer (__builtin_elementwise_fma...). On
# a distribution with clang 17+ this isn't needed.
set -euo pipefail
cd "$(dirname "$0")/.."
VER=18.1.8
NAME=clang+llvm-$VER-x86_64-linux-gnu-ubuntu-18.04
SHA=54ec30358afcc9fb8aa74307db3046f5187f9fb89fb37064cdde906e062ebf36
DL=build/llvm-dl
[ "$(uname -m)" = x86_64 ] || { echo "no pinned clang for $(uname -m): install clang 17 or newer"; exit 1; }
mkdir -p "$DL"
[ -f "$DL/$NAME.tar.xz" ] || curl -fL --proto '=https' -o "$DL/$NAME.tar.xz" \
    "https://github.com/llvm/llvm-project/releases/download/llvmorg-$VER/$NAME.tar.xz"
GOT=$(sha256sum < "$DL/$NAME.tar.xz" | cut -d' ' -f1)
[ "$GOT" = "$SHA" ] || { echo "$NAME.tar.xz: sha256 $GOT, expected $SHA"; exit 1; }
rm -rf build/llvm && mkdir -p build/llvm
tar -xJf "$DL/$NAME.tar.xz" -C build/llvm --strip-components=1 \
    "$NAME"/bin/{clang,clang-18,clang++,lld,ld.lld} "$NAME/lib/clang"
build/llvm/bin/clang --version | head -1
