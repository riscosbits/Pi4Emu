#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Build a Linux x86-64 engine from a Pi4Emu checkout or the source kit.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=$(cd "$here/../.." && pwd)
jobs=${JOBS:-2}
test "$(uname -sm)" = "Linux x86_64" || { echo "Use Linux x86-64" >&2; exit 2; }
test -f "$src/configs/devices/aarch64-softmmu/pi4.mak" || { echo 'Missing pi4.mak' >&2;exit 1; }
case "$src" in *' '*) echo "Use a build tree without spaces" >&2;exit 2;; esac
card=""
if [[ "$#" != 0 ]]; then
    if [[ $# != 2 || $1 != --profile ]]; then
        echo 'Usage: build-linux.sh [--profile /path/to/card.img]' >&2;exit 2
    fi
    card=$(realpath -e "$2")
    test "$(sha256sum "$card" | cut -d ' ' -f 1)" = ea3ab005e2f13b99036b21b1ab4d45d05c68fb2febbdb64b651cb018129783e0 || { echo "Expected an original 2 GiB Pi4Emu card.img" >&2;exit 2; }
    test -f "$here/factory/sd.qcow2" || { echo 'Place the Linux package factory folder alongside this script to train.' >&2;exit 2; }
fi
extra=()
if [[ "${OFFLINE:-0}" == 1 ]]; then extra+=(--disable-download); fi
cd "$src"
build=build-pi4-linux
mkdir -p "$build"
cd "$build"
if [[ ! -f build.ninja ]]; then
    ../configure --target-list=aarch64-softmmu --without-default-features --disable-vvfat \
        --without-default-devices --with-devices-aarch64=pi4 --enable-tcg \
        --enable-system --enable-fdt=system --enable-pixman --enable-sdl \
        --enable-plugins --disable-werror --disable-debug-info --audio-drv-list=sdl \
        --extra-cflags="-ffile-prefix-map=$src=/pi4emu" "${extra[@]}"
fi
engine=qemu-system-aarch64
compile_stage() {
    python3 "$here/optimise-linux.py" "$1"
    ninja -f "pi4-$1.ninja" -j "$jobs" "$engine"
}
if [[ -n "$card" ]]; then
    compile_stage train
    python3 -B "$here/train-linux.py" "./$engine" "$here/factory" "$card"
    python3 "$here/cpu-linux.py" "./$engine" "./$engine" --profile
    compile_stage lto
else
    compile_stage plain
fi
python3 "$src/riscos-pi4/windows-studio/studio-sanity.py" "./$engine" "./$engine"
strip --strip-unneeded -o pi4emu-linux "$engine"
echo "Linux engine ready in $PWD/pi4emu-linux"
