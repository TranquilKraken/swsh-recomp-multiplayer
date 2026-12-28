#!/bin/bash
# make deps-linux: what the Linux build (the Steam Deck's AppImage) links against instead of the distribution's packages,
# built from pinned sources into build/deps-linux. Ubuntu 22.04 (the glibc the release is built on) has no SDL 3 and an
# older FFmpeg / shaderc, and distributions' FFmpeg is a GPL build: this one is LGPL only, with just what the game's
# movies need (the same configuration as tools/build_deps_windows.sh).
#   SDL 3 (zlib)            shared; it opens X11 / Wayland / PipeWire / PulseAudio at run time, whichever is there
#   FFmpeg (LGPL 2.1)       shared, as the LGPL asks
#   shaderc (Apache 2.0)    static (GLSL -> SPIR-V)
#   Vulkan headers, VMA     headers only; the loader (libvulkan.so.1) is always the system's
# Sources come from the projects' GitHub repositories, each at the commit its release tag names.
# Needs: tools/setup_linux.sh's packages. Skipped when its output exists (delete build/deps-linux to redo).
set -euo pipefail
cd "$(dirname "$0")/.."
P=$PWD/build/deps-linux
S=$P/src
mkdir -p "$S" "$P/lib" "$P/include"
JOBS=$(nproc)
export CC=${CC:-clang} CXX=${CXX:-clang++}

fetch() {  # name url commit: only that commit, whatever a tag may point to later
    [ "$(git -C "$S/$1" rev-parse HEAD 2>/dev/null)" = "$3" ] && return
    rm -rf "${S:?}/$1" && git init -q "$S/$1"
    git -C "$S/$1" fetch -q --depth 1 "$2" "$3"
    git -C "$S/$1" -c advice.detachedHead=false checkout -q FETCH_HEAD
}
cmake_build() {  # source build-dir options...
    local src=$1 dir=$2; shift 2
    cmake -S "$src" -B "$dir" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$P" -DCMAKE_INSTALL_LIBDIR=lib "$@" >"$dir.log" 2>&1 ||
        { tail -40 "$dir.log"; exit 1; }
    cmake --build "$dir" -j"$JOBS" >>"$dir.log" 2>&1 || { tail -40 "$dir.log"; exit 1; }
}

if [ ! -f "$P/include/vulkan/vulkan.h" ]; then
    fetch vulkan-headers https://github.com/KhronosGroup/Vulkan-Headers.git b32b336a4e540ca06c830c48deee337b6f5bca20  # v1.4.372
    cp -R "$S"/vulkan-headers/include/{vulkan,vk_video} "$P/include/"
fi

if [ ! -f "$P/include/vk_mem_alloc.h" ]; then
    fetch vma https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator.git 3aa921224c154a0d2c43912bc88e1c42ce1f7607  # v3.4.0
    cp "$S/vma/include/vk_mem_alloc.h" "$P/include/"
fi

if [ ! -f "$P/lib/libSDL3.so" ]; then
    fetch sdl https://github.com/libsdl-org/SDL.git 4efb4a0d95e8187a77f2574d197e6843e483c5bf  # release-3.4.22
    cmake_build "$S/sdl" "$S/sdl-build" -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF
    # (a missing -dev package only drops that backend: a release without these would have no window, sound or pads)
    for b in VIDEO_DRIVER_X11 VIDEO_DRIVER_WAYLAND AUDIO_DRIVER_PIPEWIRE AUDIO_DRIVER_PULSEAUDIO JOYSTICK_HIDAPI LIBUDEV_H DBUS_DBUS_H; do
        grep -rqE "^#define (SDL|HAVE)_$b 1" "$S/sdl-build"/include-config-*/ ||
            { echo "deps-linux: SDL was built without $b (tools/setup_linux.sh installs what it needs)"; exit 1; }
    done
    cmake --install "$S/sdl-build" >>"$S/sdl-build.log"
fi

if [ ! -f "$P/lib/libavcodec.so" ]; then
    fetch ffmpeg https://github.com/FFmpeg/FFmpeg.git 946fcce07b6dcd0331c8cc609192aeff5e1924f8  # n9.0.2
    (cd "$S/ffmpeg" && ./configure --prefix="$P" --cc="$CC" --cxx="$CXX" --enable-shared --disable-static \
        --disable-autodetect --disable-programs --disable-doc --disable-network --disable-avdevice --disable-avfilter \
        --disable-everything \
        --enable-protocol=file --enable-demuxer=matroska,mov \
        --enable-decoder=vp9,vp8,vorbis,opus,h264,aac --enable-parser=vp9,vp8,vorbis,opus,h264,aac \
        && make -j"$JOBS" && make install) >"$S/ffmpeg.log" 2>&1 || { tail -40 "$S/ffmpeg.log"; exit 1; }
fi
grep -q -- '--enable-gpl\|--enable-version3' "$S/ffmpeg/ffbuild/config.mak" && { echo "deps-linux: FFmpeg is not LGPL 2.1"; exit 1; }
for c in OPUS VORBIS VP9 VP8 H264 AAC; do  # (every decoder the game needs, really built: configure drops missing deps quietly)
    grep -q "^#define CONFIG_${c}_DECODER 1" "$S/ffmpeg/config_components.h" || { echo "deps-linux: FFmpeg built without $c"; exit 1; }
done

if [ ! -f "$P/lib/libshaderc_combined.a" ]; then
    fetch shaderc https://github.com/google/shaderc.git a990be083b48bd2357fe0c2db553ca92ac125494  # v2026.5
    dep() { python3 -c 'import re, sys; print(re.search(r"'"'$1'"'\s*:\s*'"'([0-9a-f]{40})'"'", open(sys.argv[1]).read())[1])' "$S/shaderc/DEPS"; }
    fetch shaderc/third_party/glslang https://github.com/KhronosGroup/glslang.git "$(dep glslang_revision)"
    fetch shaderc/third_party/spirv-headers https://github.com/KhronosGroup/SPIRV-Headers.git "$(dep spirv_headers_revision)"
    fetch shaderc/third_party/spirv-tools https://github.com/KhronosGroup/SPIRV-Tools.git "$(dep spirv_tools_revision)"
    cmake_build "$S/shaderc" "$S/shaderc-build" -DSHADERC_SKIP_TESTS=ON -DSHADERC_SKIP_EXAMPLES=ON -DSHADERC_SKIP_COPYRIGHT_CHECK=ON \
        -DSPIRV_SKIP_TESTS=ON -DSPIRV_SKIP_EXECUTABLES=ON
    cp "$S/shaderc-build/libshaderc/libshaderc_combined.a" "$P/lib/"
    cp -R "$S/shaderc/libshaderc/include/shaderc" "$P/include/"
fi
echo "deps-linux: $(cd "$P/lib" && ls -d ./*.so ./*.a | xargs -n1 basename | tr '\n' ' ')"
