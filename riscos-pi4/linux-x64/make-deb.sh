#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Build only. No sudo, package installation or post-install hooks.
set -eu
dir=$(cd "$(dirname "$0")" && pwd)
out=$(realpath -m "${1:-pi4emu-linux-preview_0.1.6~preview1_amd64.deb}")
test ! -e "$out" || { echo "Choose a new output path" >&2; exit 1; }
test "$(dpkg --print-architecture)" = amd64 || { echo 'Use an amd64 host' >&2;exit 1; }
cd "$dir"
test -f factory/sd.qcow2 && test -x qemu-system-aarch64 || { echo 'Run inside the Linux binary kit.' >&2;exit 1; }
python3 -B - "$out" <<'PY'
from pathlib import Path
import tempfile
import subprocess
import sys

with tempfile.TemporaryDirectory() as tmp:
    root=Path(tmp)/'pkg'
    subprocess.run([sys.executable,'-B','stage-linux.py',str(root)],check=True)
    meta=root/'DEBIAN'
    meta.mkdir(mode=0o755)
    size=sum((f.stat().st_size+1023)//1024 for f in root.rglob('*') if f.is_file() and not f.is_symlink())
    (meta/'control').write_text(f"""Package: pi4emu-linux-preview
Version: 0.1.6~preview1
Architecture: amd64
Maintainer: Pi4Emu <build@localhost.invalid>
Section: misc
Priority: optional
Installed-Size: {size}
Depends: ca-certificates, udisks2, libnotify-bin, libc6 (>= 2.38), libglib2.0-0t64, libfdt1, libsdl2-2.0-0, libpixman-1-0, zlib1g, python3 (>= 3.11), python3-gi, gir1.2-gtk-3.0
Description: Pi4Emu Linux x86-64 preview for RISC OS
 Starts a private RISC OS 5.31 desktop using a separately supplied
 Raspberry Pi SD base. Includes the Linux launcher and display engine.
""")
    subprocess.run(['dpkg-deb','--root-owner-group','-Zxz','-z3','--build',str(root),sys.argv[1]],check=True)
PY
