#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Create the common Linux application tree for the DEB and RPM packages."""
from pathlib import Path
import shutil
import sys

kit = Path(__file__).resolve().parent
root = Path(sys.argv[1]).resolve()
root.mkdir()
app = root/'usr/lib/pi4emu-linux-preview'
docs = root/'usr/share/doc/pi4emu-linux-preview'
menu = root/'usr/share/applications'
commands = root/'usr/bin'
for folder in (app, docs, menu, commands):
    folder.mkdir(parents=True)
for name in ('Pi4Emu','qemu-system-aarch64','pi4.py','pi4_control.py',
             'riscos_screenshot.py','settings.py','sd_backup.py','pi4_rom.py',
             'setup-linux.py','check-display.py','PiControl,ffa','pi4_usb.py','Pi4USB,ff8'):
    shutil.copyfile(kit/name, app/name)
    if name in ('Pi4Emu','qemu-system-aarch64'):
        (app/name).chmod(0o755)
shutil.copytree(kit/'factory',app/'factory')
(commands/'pi4emu-linux').symlink_to('../lib/pi4emu-linux-preview/Pi4Emu')
for name in ['README.md','COPYING','COPYING.LIB','QEMU-NOTICES.txt','linux-x64.patch']:
    shutil.copyfile(kit/name, docs/name)
shutil.copyfile(kit/'LICENCES.md', docs/'copyright')
(menu/'pi4emu-linux.desktop').write_text("""[Desktop Entry]
Type=Application
Name=Pi4Emu Linux
Comment=Run RISC OS on an emulated Raspberry Pi 4
TryExec=pi4emu-linux
Exec=pi4emu-linux
Icon=computer
Terminal=false
Categories=System;Emulator;
StartupNotify=false
Actions=Start;

[Desktop Action Start]
Name=Start with saved settings
Exec=pi4emu-linux --start
""")
for path in [root, *root.rglob('*')]:
    if path.is_symlink():
        continue
    path.chmod(0o755 if path.is_dir() or path in (app/'Pi4Emu',app/'qemu-system-aarch64') else 0o644)
