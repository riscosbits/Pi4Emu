# Pi4Emu

Run RISC OS on an emulated Raspberry Pi 4 with a desktop launcher, persistent SD storage, a shared HostFS folder and optional local control through Pi4Control.

[Download Pi4Emu 0.1.6](https://github.com/riscosbits/Pi4Emu/releases/tag/v0.1.6) · [CM5 installation](riscos-pi4/CM5.md) · [Linux installation](riscos-pi4/linux-x64/README.md)

## Setting up HostFS boot

**Start with SDFS. Run `SetupHost` once before choosing HostFS.** Downloading the SD image prepares the SDFS desktop. Selecting HostFS in the launcher does not copy that desktop. You can keep using SDFS and share files through HostFS without doing this setup.

1. Choose **Boot from → SDFS** with the supplied RISC OS 5.31 ROM. Start Pi4Emu.
2. Open **HostFS** on the RISC OS icon bar. For first-time setup, use an empty share. If it contains your files, keep them and use a fresh instance or a separate Windows extraction.
3. On the **RISC OS desktop**, press **F12**, type the following command and press **Return**. Use the RISC OS command line inside the emulator.

   ```text
   Run SDFS::0.$.!Boot.Resources.Pi4Boot.SetupHost
   ```

4. Wait for **Done**. Copying `!Boot` and the standard desktop folders can take several minutes. Press **Return**, shut down RISC OS and close the emulator window.
5. Reopen the launcher for the **same instance**. Select **Boot from → HostFS** and start it. On Linux and CM5, use **Save and start** even if the completion message mentions Pi4.exe.

**Check the result.** Press **F12**, enter `Show Boot$Dir` and press **Return**. A path starting with `HostFS:` confirms that the shared desktop is in use. Press **Return** to go back to the desktop.

**To switch back**, shut down and select **SDFS**. The two desktops do not synchronise. Keep the SD image because HostFS boot still uses it to start the drivers. Back up the HostFS folder separately from SD backups.

[Find the HostFS folder or troubleshoot setup](riscos-pi4/boot/README.md#if-setup-stops)

## Install the Windows x64 release

1. [Download Pi4Emu v0.1.6 for Windows x64](https://github.com/riscosbits/Pi4Emu/releases/download/v0.1.6/Pi4Emu-v0.1.6-Windows-x64.zip). Extract everything to a new writable folder with at least 5 GB free. You need Windows x64, .NET Framework 4.8 and Direct3D 11.
2. Open **Pi4.exe** and choose **Start Pi 4**. If asked, choose **Yes** to download the [RISC OS Open Pi 5.30 SD archive](https://www.riscosopen.org/content/downloads/raspberry-pi) once (155 MiB). The launcher checks the ZIP, creates a 2 GiB `card.img` and verifies it before starting. For offline setup choose **No** and select the original `RISCOSPi.5.30.zip` or a matching Pi4Emu `card.img`.
3. The default is 4 GB of guest RAM. Choose 2 GB if host memory is limited. Shut down RISC OS before closing its window. Use **Start-Pi4-Studio.cmd** to launch with your saved settings next time.

The kit includes the RISC OS 5.31 development ROM, CMOS settings and a clean writable layer. The base SD comes directly from RISC OS Open or your existing copy. Keep `Pi4-portable.txt` beside the launcher.

## What's new in 0.1.5 for Windows x64

- Choose SDFS or HostFS from one Windows launcher, with separate saved settings and SD backups.
- Keep Pi4Boot modules inside !Boot and reuse the installed Control Bridge module.
- Create missing HostFS-531 folders automatically.
- Scale windows proportionally or choose centred 1:1 pixels.
- Speed up supported 16-colour masked icons and correct GraphicsV overlay reporting.

## What's new in 0.1.4

* Faster ARM emulation, rectangle copies, line drawing and shape fills. See [performance results](riscos-pi4/Performance.md) for the Windows measurements and the slower 16-colour icon test.
* Toggle Windows full screen with **Ctrl+Alt+F** or **Alt+Enter**. Move the pointer to the top centre to use **Exit full screen**.
* Experimental [Windows ARM64](https://github.com/riscosbits/Pi4Emu/releases/download/v0.1.4/Pi4Emu-v0.1.4-Windows-ARM64.zip) and [Compute Module 5](https://github.com/riscosbits/Pi4Emu/releases/download/v0.1.4/Pi4Emu-v0.1.4-CM5-kit.zip) builds. See [platform status](riscos-pi4/Builds.md).

## Controls and upgrades

* Point at an icon or window and press the keyboard **Menu** (Application) key. It works like the middle mouse button. You can still use the physical middle button.
* In the Windows launcher, enable **HostNet sockets** and choose **Automatic (Windows)**, **Manual IPv4** or **Use SD card** under **DNS server**. See the [networking guide](https://github.com/riscosbits/Pi4Emu/releases/download/v0.1.5/Pi4Emu-v0.1.5-Windows-Networking.pdf).
* Install this release in a new folder. Keep your old SD overlay and shared drive backed up. Replacing an existing overlay with a clean one discards your SD changes.

## Linux x64

| Linux x64 build | Status | Distribution |
| --- | --- | --- |
| [DEB](https://github.com/riscosbits/Pi4Emu/releases/download/v0.1.6/Pi4Emu-v0.1.6-Linux-x64.deb) | Tested | Ubuntu 24.04 (WSL2) |
| [Portable](https://github.com/riscosbits/Pi4Emu/releases/download/v0.1.6/Pi4Emu-v0.1.6-Linux-x64.tar.gz) | Tested | Ubuntu 24.04 (WSL2) |
| DEB and portable | Untested | Native Ubuntu 24.04, Ubuntu 26.04, Linux Mint 22, Debian 13 |
| [RPM](https://github.com/riscosbits/Pi4Emu/releases/download/v0.1.6/Pi4Emu-v0.1.6-Linux-x64.rpm) | Experimental, untested | Fedora |

## Keep your work

* The base SD stays read-only. Changes are stored in `State/Pi4-531.qcow2`. Use **ROMs and storage** to back up the SD while stopped.
* The guest can write to `HostFS-531` as `HostFS:$`. Back up this folder separately. Keep your settings, imported ROMs and their profiles when migrating.
* Extract each full Windows package into a fresh folder. Overwriting a working installation could replace your SD changes. Copy your documents through HostFS. Restoring an older SD overlay also restores its older system modules.

HostNet uses Windows sockets. LAN discovery for ShareFS and Access remains unverified. Control Bridge is off by default. Enable it only for trusted local programs. See **Pi4-Studio.html** in the ZIP for bridge commands, MCP configuration, screen settings and ROM import. The bundled ROM supports the 4 GB setting. The 8 GB setting requires an appropriate specialist ROM.

## Source

Based on Alban Read's RISC OS QEMU A72 project.

[Windows build instructions](riscos-pi4/windows-studio/BUILD-Studio.md) · [Licence and source information](LICENCES.md)

## Licence

The QEMU emulator as a whole is licensed under [GNU GPL version 2](LICENSE). See [QEMU’s licensing notes](QEMU-NOTICES.txt) and [LICENCES.md](LICENCES.md) for the Windows tools, guest modules, ROM, libraries and source downloads. Keep the accompanying notices with the software.
