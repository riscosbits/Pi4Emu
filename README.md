# Pi4Emu for Windows

Run RISC OS on an emulated Raspberry Pi 4 with a Windows launcher, persistent SD storage, a shared HostFS folder and optional local control through Pi4Control.

## Install the Windows x64 release

1. Download **Pi4Emu-v0.1.1-Windows-x64.zip** from [Releases](https://github.com/riscosbits/Pi4Emu/releases). The automatic GitHub source archives are for development.
2. Extract the whole archive to a new writable folder. Allow at least 3 GB of space and use Windows x64 with .NET Framework 4.8 and Direct3D 11.
3. Open **Pi4.exe** and choose **Start Pi 4**. The default is 4 GB of guest RAM. Choose 2 GB if host memory is limited. The first start checks the SD image.
4. Shut down RISC OS before closing its window. Use **Start-Pi4-Studio.cmd** to launch with your saved settings next time.

The kit includes a 5.31 development ROM, the [RISC OS Open Raspberry Pi](https://www.riscosopen.org/content/downloads/raspberry-pi) 5.30 desktop distribution and a clean writable layer prepared for 5.31. Keep `card.img` and `Pi4-portable.txt` beside the launcher. The latter selects portable mode.

Version 0.1.1 includes [Direct3D updates and 32-bit sprite acceleration](riscos-pi4/windows-studio/GRAPHICS.md). The supplied SD starts with GVFill 1.04 and HostNet 6.01, including the [PackMan list update fix](riscos-pi4/hostnet/tests/packman.md). Font rendering is unchanged. Check the installed versions with `*Help GVFill` and `*Help Internet`.

## Keep your work

* The base SD stays read-only. Changes are stored in `State/Pi4-531.qcow2`. Use **ROMs and storage** to back up the SD while stopped.
* The guest can write to `HostFS-531` as `HostFS:$`. Back up this folder separately. Keep your settings, imported ROMs and their profiles when migrating.
* Extract every new release into a fresh folder. Overwriting a working installation could replace your SD changes. Copy your documents through HostFS. Restoring an older SD overlay also restores its older system modules.

HostNet uses Windows sockets. LAN discovery for ShareFS and Access remains unverified. Control Bridge is off by default. Enable it only for trusted local programs. See **Pi4-Studio.html** in the ZIP for bridge commands, MCP configuration, screen settings and ROM import. The bundled ROM supports the 4 GB setting. The 8 GB setting requires an appropriate specialist ROM.

## Source

Based on Alban Read's [RISC OS QEMU A72 project](https://github.com/riscosbits/RISCOSQEMUA72/tree/e210a50bca55529c4903b0e51c1ae4ae810f99ce) at `e210a50bca55529c4903b0e51c1ae4ae810f99ce`. This snapshot includes the CPU, display, DMA, host services and Windows Studio changes. The upstream GitHub Actions workflows are omitted. See the [QEMU readme](README.rst), [Pi 4 documentation](riscos-pi4/README.md), [Windows build guide](riscos-pi4/windows-studio/BUILD-Studio.md) and [launcher and bridge sources](riscos-pi4/windows-studio/studio).

The release media live in GitHub Releases. For 0.1.1, use Python 3.11 or newer, the published 0.1.0 ZIP and the [verified release inputs](riscos-pi4/windows-studio/BUILD-Studio.md). Run from a clean checkout of the release commit.

```powershell
python riscos-pi4/windows-studio/bundle-update.py Pi4Emu-v0.1.0-Windows-x64.zip inputs Pi4Emu-v0.1.1-Windows-x64.zip
```

The script carries forward the verified 2 GiB base card, refreshes the clean overlays and writes the ZIP and checksum. See [COPYING](COPYING), [COPYING.LIB](COPYING.LIB), individual source notices and the ROM and dependency notices in the Windows package.
