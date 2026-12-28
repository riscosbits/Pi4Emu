#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Run on Linux x86-64. Point LLVM_MINGW at the extracted LLVM-MinGW toolchain
# and WINARM_PREFIX at a private ARM64 MSYS2 clangarm64 development prefix.
set -euo pipefail
src=$(cd "$(dirname "$0")/../.." && pwd)
: "${LLVM_MINGW:?Extract the LLVM MinGW toolchain and set LLVM_MINGW}"
: "${WINARM_PREFIX:?Set WINARM_PREFIX to the ARM64 development prefix}"
tools=$(realpath "$LLVM_MINGW")
win=$(realpath "$WINARM_PREFIX")
export PATH="$tools/bin:$PATH"
export PKG_CONFIG=$(command -v pkgconf)
build="$src/build-win-arm64"
mkdir -p "$build/pc"
cd "$build"
for pc in "$win"/lib/pkgconfig/*.pc;do
  sed "s|^prefix=.*|prefix=$win|" "$pc" > "pc/$(basename "$pc")"
done
export PKG_CONFIG_LIBDIR="$build/pc"
unset CPATH LIBRARY_PATH PKG_CONFIG_PATH PKG_CONFIG_SYSROOT_DIR
"$PKG_CONFIG" --modversion glib-2.0 gmodule-2.0 pixman-1 zlib
if ! test -e build.ninja;then
 "$src/configure" --cross-prefix=aarch64-w64-mingw32- --cpu=aarch64 \
  --cc=aarch64-w64-mingw32-clang --cxx=aarch64-w64-mingw32-clang++ \
  --target-list=aarch64-softmmu --without-default-features --disable-vvfat --without-default-devices \
  --with-devices-aarch64=pi4 --enable-tcg --enable-system --enable-fdt=internal \
  --enable-pixman --enable-dx11 --disable-werror --disable-debug-info \
  --disable-download --audio-drv-list=dsound \
  --extra-cflags="-ffile-prefix-map=$src=/pi4emu -ffile-prefix-map=$win=/clangarm64 -ffile-prefix-map=$tools=/llvm-mingw -I$win/include" \
  --extra-ldflags="-L$win/lib"
fi
ninja -j"${JOBS:-3}" qemu-system-aarch64.exe
aarch64-w64-mingw32-strip --strip-unneeded -o pi4-arm64.exe qemu-system-aarch64.exe
llvm-readobj --file-header pi4-arm64.exe | grep IMAGE_FILE_MACHINE_ARM64
