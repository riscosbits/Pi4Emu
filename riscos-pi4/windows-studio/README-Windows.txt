Pi4Emu 0.1.2 for Windows x64

Extract the whole ZIP to a new writable folder with at least 3 GB free.
Keep this Pi4-portable.txt marker beside Pi4.exe. The launcher requires
.NET Framework 4.8. QEMU and the RISC OS 5.31 ROM are included.

Open Pi4.exe and choose Start Pi 4. If asked, choose Yes to get the
original 5.30 SD ZIP (155 MiB) directly from RISC OS Open. For offline
setup choose No and select RISCOSPi.5.30.zip or a matching card.img.
The launcher checks the archive and creates a verified 2 GiB card.img.
Allow time for the first boot. Use 2 GB on hosts with limited free memory.
Start-Pi4-Studio.cmd starts the guest directly with the saved settings.

The system uses the RISC OS 5.31 development ROM with the RISC OS Open
5.30 SD distribution and a prepared writable layer. Keep card.img intact.
Its SHA-256 digest is
ea3ab005e2f13b99036b21b1ab4d45d05c68fb2febbdb64b651cb018129783e0

SD changes go into State\Pi4-531.qcow2. HostFS:$ maps to HostFS-531.
Shut down RISC OS before closing the emulator. Back up the State and
HostFS-531 folders separately while stopped. Keep any imported ROMs.
Extract updates to a fresh folder to avoid overwriting your work.
The supplied SD includes GVFill 1.04 for 32-bit masked sprites and alpha
blending, and HostNet 6.01 for the PackMan list update fix. Restoring
an older SD also restores its older modules. Transfer documents through
HostFS to keep the new modules.

Control Bridge is optional and starts disabled. Enable it only for trusted
local software. See Pi4-Studio.html for controls, backups and MCP setup.
The ROM notices are in Pi4-531 and emulator licences are in Pi4-Studio.
See LICENCES.md for terms and source code. Keep the notices together.
