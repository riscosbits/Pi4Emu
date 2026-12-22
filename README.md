# Pi4Emu for Windows

Run RISC OS on an emulated Raspberry Pi 4 with a Windows launcher, persistent SD storage, a shared HostFS folder and optional local control through Pi4Control.

## Install the Windows x64 release

1. [Download Pi4Emu v0.1.2 for Windows x64](https://github.com/riscosbits/Pi4Emu/releases/download/v0.1.2/Pi4Emu-v0.1.2-Windows-x64.zip). Extract everything to a new writable folder with at least 3 GB free. You need Windows x64, .NET Framework 4.8 and Direct3D 11.
2. Open **Pi4.exe** and choose **Start Pi 4**. If asked, choose **Yes** to download the [RISC OS Open Pi 5.30 SD archive](https://www.riscosopen.org/content/downloads/raspberry-pi) once (155 MiB). The launcher checks the ZIP, creates a 2 GiB `card.img` and verifies it before starting. For offline setup choose **No** and select the original `RISCOSPi.5.30.zip` or a matching Pi4Emu `card.img`.
3. The default is 4 GB of guest RAM. Choose 2 GB if host memory is limited. Shut down RISC OS before closing its window. Use **Start-Pi4-Studio.cmd** to launch with your saved settings next time.

The kit includes the RISC OS 5.31 development ROM, CMOS settings and a clean writable layer. The base SD comes directly from RISC OS Open or your existing copy. Keep `Pi4-portable.txt` beside the launcher.

## What's new in 0.1.2

[CPU 03](riscos-pi4/windows-studio/CPU-03.md) speeds up ARM branches and common memory writes at all resolutions. On the development PC, branch and stack microbenchmarks improved by 13.6% and 16.2%. Desktop performance varies by workload.

The release retains [Direct3D updates and 32-bit sprite acceleration](riscos-pi4/windows-studio/GRAPHICS.md). The clean SD layer includes GVFill 1.04 and HostNet 6.01 with the [PackMan list update fix](riscos-pi4/hostnet/tests/packman.md). Check them with `*Help GVFill` and `*Help Internet`.

## Keep your work

* The base SD stays read-only. Changes are stored in `State/Pi4-531.qcow2`. Use **ROMs and storage** to back up the SD while stopped.
* The guest can write to `HostFS-531` as `HostFS:$`. Back up this folder separately. Keep your settings, imported ROMs and their profiles when migrating.
* Extract every new release into a fresh folder. Overwriting a working installation could replace your SD changes. Copy your documents through HostFS. Restoring an older SD overlay also restores its older system modules.

HostNet uses Windows sockets. LAN discovery for ShareFS and Access remains unverified. Control Bridge is off by default. Enable it only for trusted local programs. See **Pi4-Studio.html** in the ZIP for bridge commands, MCP configuration, screen settings and ROM import. The bundled ROM supports the 4 GB setting. The 8 GB setting requires an appropriate specialist ROM.

## Source

Based on Alban Read's [RISC OS QEMU A72 project](https://github.com/riscosbits/RISCOSQEMUA72/tree/e210a50bca55529c4903b0e51c1ae4ae810f99ce) at `e210a50bca55529c4903b0e51c1ae4ae810f99ce`. This snapshot includes the CPU, display, DMA, host services and Windows Studio changes. The upstream GitHub Actions workflows are omitted. See the [QEMU readme](README.rst), [Pi 4 documentation](riscos-pi4/README.md), [Windows build guide](riscos-pi4/windows-studio/BUILD-Studio.md) and [launcher and bridge sources](riscos-pi4/windows-studio/studio).

## Licence

The QEMU emulator as a whole is licensed under [GNU GPL version 2](COPYING). See [LICENSE](LICENSE) for QEMU's licensing rules and [LICENCES.md](LICENCES.md) for the Windows tools, guest modules, ROM, libraries and source downloads. Keep the accompanying notices with the software.
