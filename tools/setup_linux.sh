#!/bin/bash
# The packages the Linux build needs (Debian / Ubuntu; releases are built on Ubuntu 22.04, so the AppImage runs on any
# system with glibc 2.35 or newer - SteamOS 3.5 and later have it). Run as root. Then: make deps-linux, tools/fetch_zig.sh,
# make appimage (docs/STEAM-DECK.md).
set -euo pipefail
export DEBIAN_FRONTEND=noninteractive
apt-get update -q
apt-get install -y -q --no-install-recommends \
    ca-certificates curl git libtinfo5 make cmake ninja-build pkg-config nasm clang lld binutils bzip2 file xz-utils unzip patchelf squashfs-tools \
    python3 python3-pip python3-venv libpython3-dev \
    libzstd-dev libvulkan-dev \
    libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxfixes-dev libxi-dev libxss-dev libxtst-dev libxkbcommon-dev \
    libwayland-dev libdecor-0-dev libegl-dev libgl-dev libgbm-dev libdrm-dev \
    libasound2-dev libpulse-dev libpipewire-0.3-dev libdbus-1-dev libibus-1.0-dev libudev-dev
