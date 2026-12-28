#!/bin/bash
# make appimage's last step: build/dist/SwShRecomp-<version>-linux-x86_64.AppImage from the built exe and helpers. The same
# contents as the Windows zip, in an AppImage's layout; no game code, no game files. Everything it needs is found from the
# executable's own place, so it also runs unpacked in any folder, which is how Recomp Launcher runs it.
#   AppRun, recomplauncher.json, the .desktop file and icon
#   usr/bin   SwShRecomp and what runtime/paths.c rt_resource looks for beside it
#   usr/lib   SDL 3, FFmpeg (libvulkan is always the system's)
# Usage: tools/make_appimage.sh <exe> <version>     (from the Makefile)
set -euo pipefail
cd "$(dirname "$0")/.."
EXE=$1 VERSION=$2
DEPS=build/deps-linux
DL=build/appimage-dl
APP=build/dist-linux/SwShRecomp.AppDir
OUT=build/dist/SwShRecomp-$VERSION-linux-x86_64.AppImage
mkdir -p "$DL" build/dist

fetch() {  # file sha256 url
    [ -f "$DL/$1" ] || curl -fsSL --proto '=https' -o "$DL/$1" "$3"
    echo "$2  $DL/$1" | sha256sum -c --quiet || { echo "$1: not the pinned file"; rm -f "$DL/$1"; exit 1; }
}
fetch runtime-x86_64 2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d \
    https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64
fetch dejavu.tar.bz2 fa9ca4d13871dd122f61258a80d01751d603b4d3ee14095d65453b4e846e17d7 \
    https://github.com/dejavu-fonts/dejavu-fonts/releases/download/version_2_37/dejavu-fonts-ttf-2.37.tar.bz2

rm -rf "$APP" && mkdir -p "$APP"/usr/{bin/gamelib-src,lib,share/licenses}
cp tools/release/linux/{AppRun,recomplauncher.json,swsh-recomp-multiplayer.desktop} "$APP/"
cp docs/icon/icon_1024.png "$APP/swsh-recomp-multiplayer.png"
ln -s swsh-recomp-multiplayer.png "$APP/.DirIcon"

B=$APP/usr/bin L=$APP/usr/share/licenses
cp "$EXE" "$B/SwShRecomp"
strip -g "$B/SwShRecomp"  # (function names stay: crash reports use them)
cp -R build/helper/lasgen build/helper/modbuilder build/zig "$B/"
cp runtime/{cpu,simd,simd_fp,gamelib}.h tools/gamelib_entry.c runtime/hle/hle_symbols.txt "$B/gamelib-src/"
cp docs/icon/icon_1024.png "$B/icon.png"
cp third_party/fonts/Baloo2/Baloo2-SemiBold.ttf "$B/"  # (headings)
tar -xjOf "$DL/dejavu.tar.bz2" dejavu-fonts-ttf-2.37/ttf/DejaVuSans.ttf > "$B/DejaVuSans.ttf"  # (the game's, runtime/hle/pl.c)
tar -xjOf "$DL/dejavu.tar.bz2" dejavu-fonts-ttf-2.37/ttf/DejaVuSansCondensed.ttf > "$B/DejaVuSansCondensed.ttf"  # (menus)

for lib in SDL3 avformat avcodec avutil swscale swresample; do
    so=$(readlink -f "$DEPS/lib/lib$lib.so")
    name=$(patchelf --print-soname "$so")
    cp "$so" "$APP/usr/lib/$name"
    strip --strip-unneeded "$APP/usr/lib/$name"
    patchelf --force-rpath --set-rpath '$ORIGIN' "$APP/usr/lib/$name"
done

cp LICENSE "$L/SwShRecomp.txt"
cp LICENSE-LASRecomp "$L/LASRecomp.txt"
cp third_party/fonts/Baloo2/OFL.txt "$L/Baloo2-OFL.txt"
tar -xjOf "$DL/dejavu.tar.bz2" dejavu-fonts-ttf-2.37/LICENSE > "$L/DejaVu.txt"
cp "$DEPS/src/sdl/LICENSE.txt" "$L/SDL3.txt"
cp "$DEPS/src/ffmpeg/COPYING.LGPLv2.1" "$L/FFmpeg-LGPL-2.1.txt"
cp "$DEPS/src/shaderc/LICENSE" "$L/shaderc.txt"
cp build/zig/LICENSE "$L/zig.txt"
cp docs/release-README.txt "$APP/README.txt"

# Nothing from the build machine: every library is in the AppImage or one any desktop Linux has
missing=$(LD_LIBRARY_PATH= ldd "$B/SwShRecomp" | grep -v "$(readlink -f "$APP")" | awk '{print $1}' |
    grep -vE '^(linux-vdso|libvulkan|libstdc\+\+|libgcc_s|libm|libc|libdl|libpthread|/lib64/ld-linux)' || true)
[ -z "$missing" ] || { echo "make_appimage: not in the AppImage: $missing"; exit 1; }
! ls "$APP/usr/lib" | grep -iE 'x264|x265|xvid|postproc'  # (no GPL codec libraries)

rm -f "$OUT" build/dist-linux/app.sqfs
mksquashfs "$APP" build/dist-linux/app.sqfs -comp zstd -Xcompression-level 19 -root-owned -noappend -quiet -no-progress
cat "$DL/runtime-x86_64" build/dist-linux/app.sqfs > "$OUT"
chmod +x "$OUT"
rm -f build/dist-linux/app.sqfs
echo "$OUT ($(du -h "$OUT" | cut -f1))"
