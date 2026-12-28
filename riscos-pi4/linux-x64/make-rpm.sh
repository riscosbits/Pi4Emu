#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Build using rpmbuild. The kit and build directory must be on Linux.
set -eu
dir=$(cd "$(dirname "$0")" && pwd)
out=$(realpath -m "${1:-pi4emu-linux-preview-0.1.6-preview1.x86_64.rpm}")
cd "$dir"
test ! -e "$out" || { echo "Choose a new output path" >&2; exit 1; }
test "$(uname -m)" = x86_64 || { echo "Use an x86-64 build host" >&2; exit 1; }
test -x qemu-system-aarch64 || { echo 'Run inside the Linux binary kit.' >&2; exit 1; }
python3 -B - "$out" <<'PY'
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

with tempfile.TemporaryDirectory(prefix='pi4-rpm-') as tmp:
    top = Path(tmp)
    subprocess.run([sys.executable,'-B','stage-linux.py',str(top/'payload')],check=True)
    spec = top/'pi4emu-linux-preview.spec'
    spec.write_text("""%global debug_package %{nil}
%global __os_install_post %{nil}
Name: pi4emu-linux-preview
Version: 0.1.6~preview1
Release: 1
Summary: Pi4Emu Linux preview for RISC OS
License: GPL-2.0-only AND Apache-2.0
URL: https://github.com/riscosbits/Pi4Emu
ExclusiveArch: x86_64
AutoReqProv: no
Requires: ca-certificates, udisks2, libnotify, python3 >= 3.11, python3-gobject, gtk3
Requires: glibc >= 2.38, libSDL2-2.0.so.0()(64bit), libfdt.so.1()(64bit)
Requires: libglib-2.0.so.0()(64bit), libgmodule-2.0.so.0()(64bit)
Requires: libpixman-1.so.0()(64bit), libz.so.1()(64bit)

%description
Run RISC OS on an emulated Pi 4 with an SDL display and GTK settings.
Provide the official SD download or a matching base image on first use.

%install
mkdir -p "%{buildroot}"
cp -a "%{_topdir}/payload/usr" "%{buildroot}/"

%files
%defattr(-,root,root,-)
/usr/bin/pi4emu-linux
/usr/lib/pi4emu-linux-preview
/usr/share/applications/pi4emu-linux.desktop
/usr/share/doc/pi4emu-linux-preview
""")
    subprocess.run(['rpmbuild','--define',f'_topdir {top}','--define','_buildhost localhost',
                    '--target','x86_64','-bb',str(spec)],check=True)
    rpm, = (top/'RPMS').glob('*/*.rpm')
    with rpm.open('rb') as src, open(sys.argv[1], 'xb') as dest:
        shutil.copyfileobj(src,dest)
PY
