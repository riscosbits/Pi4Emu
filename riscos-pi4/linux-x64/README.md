# Pi4Emu for Linux x86-64

Pi4Emu 0.1.6 runs RISC OS 5.31 on the emulated Raspberry Pi 4. Linux has its own GTK settings window, SDL display and local control socket.

**First boot → SDFS.** To boot from HostFS, [run SetupHost once from the SDFS desktop](#setting-up-hostfs-boot) before changing **Boot from**.

## Installation

Use one package. Run the appropriate command from the folder containing the download. Both installers add **Pi4Emu Linux** to the application menu. Start it as your normal user with `pi4emu-linux`. The packages are unsigned. Verify them against the supplied SHA-256 list before installing.

| Platform | Installation |
| --- | --- |
| Ubuntu 24.04 x86-64 | `sudo apt install ./Pi4Emu-v0.1.6-Linux-x64.deb` |
| Fedora x86-64, experimental | `sudo dnf install ./Pi4Emu-v0.1.6-Linux-x64.rpm` |
| Manual installation | Extract `Pi4Emu-v0.1.6-Linux-x64.tar.gz` on Linux and start `./Pi4Emu` in the extracted directory. |

Ubuntu 24.04 under WSL2 is the tested runtime. The binary requires glibc 2.38 or later, Python 3.11 or later, GLib, pixman, zlib, libfdt and SDL2. The settings and first-run windows require GTK 3 and Python GObject bindings. Debian 13, Linux Mint 22 and Ubuntu 26.04 are possible DEB targets. They have not been tested here. The Fedora RPM has been checked as a package only. Debian 12 and Ubuntu 22.04 require a separate build. The host needs x86-64. The aarch64 name of the executable identifies the guest.

## First launch

Use Ubuntu 24.04 x86-64 or a compatible distribution. Keep the installation and writable data on a Linux filesystem. Allow at least 3 GB for the desktop plus additional space for your files. The guest starts with 2 GB of RAM.

1. Open **Pi4Emu Linux** from the application menu or run the portable launcher.
2. Select **Download and create desktop**. Pi4Emu downloads 155 MiB from [RISC OS Open](https://www.riscosopen.org/content/downloads/raspberry-pi), verifies the ZIP and the finished card, then adds the included 5.31 ROM and writable SD layer.
3. For offline setup, select **Use a local RISCOSPi.5.30.zip or card.img** instead. Keep the original ZIP compressed. Pi4Emu leaves your source file untouched.
4. Leave **Boot from** set to **SDFS** and select **Save and start**. Shut down RISC OS before closing the window. To run with saved settings, choose the menu's start action or run `./Pi4Emu --start` from the portable folder.

For a portable installation on Ubuntu 24.04 these packages supply the runtime and optional settings interface.

```sh
sudo apt install python3 python3-gi gir1.2-gtk-3.0 libsdl2-2.0-0 libfdt1 libglib2.0-0t64 libpixman-1-0 zlib1g
```

Each installer places its files under `/usr/lib/pi4emu-linux-preview`. Its command is `pi4emu-linux`. The default desktop for either installation is `~/.local/share/Pi4Emu/default` or the equivalent under `XDG_DATA_HOME`. Use `--instance /path/to/desktop` to open a different private folder.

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

### If setup stops

- **HostFS already contains files.** If you previously completed setup in this instance, select HostFS and check `Boot$Dir`. If a copy was interrupted, preserve that folder and start with an empty share in a new instance.
- **SetupHost is missing.** Older writable SD layers can lack the setup files. Keep your existing desktop and create a fresh one using the current release. On Linux or CM5, run `pi4emu-linux --instance "$HOME/Pi4Emu-HostFS"` in a Linux terminal with an unused folder name. Use that same command each time you reopen this instance.
- **Looking for the files on the host?** The default Linux share is `~/.local/share/Pi4Emu/default/HostFS` unless you changed the data directory or instance. Windows uses `HostFS-531` in the extracted folder. The installed CM5 and Linux guide is `/usr/share/doc/pi4emu-linux-preview/README.md`.

## Settings and input

- **Startup resolution** sets the preferred monitor timing. Choose Automatic for the guest default. A mode saved in RISC OS can override the monitor preference. To follow it, use the Native setting in RISC OS. Display Manager changes the current session.
- **Menu key** With the emulator window focused, point at an icon or window and press the keyboard Menu key (also called Application) to open its RISC OS menu. It works like the middle mouse button.
- **Window size** is independent. At native size a guest pixel occupies one display pixel. When resized, the whole desktop scales uniformly with black borders as needed. The USB tablet follows the displayed image. Use Ctrl+Alt+F for full screen. The mouse moves freely between the guest and the host.
- **Memory** offers 2 GB or 4 GB. Check available host memory, especially under WSL. Close any existing guest before switching.
- **RAM storage** uses normal memory by default, except for a 4 GB guest under WSL. There it uses a temporary file on the instance filesystem, allowing Linux to reclaim idle pages. You can override either choice. Keep at least the size of guest RAM plus 1 GiB available on disk for file-backed RAM. The file is unlinked immediately and released at shutdown. It does not preserve a session.
- **Display** uses direct updates by default. Choose SDL compatibility if the host's window surface does not display correctly. Both modes use the separate Pi pointer layer.
- **ROM image** accepts a trusted Pi RISCOS.IMG or a ZIP containing one such file. Save pins an imported copy under `ROMs`. The first launch prepares its CMOS. For an unfamiliar compressed ROM, the Pi HAL may run briefly with no SD, HostFS or host networking to locate EtherGENET. ROMs without a supported module layout may be rejected. Select **Bundled ROM** to return to 5.31. Automatic colour order uses native colours for the known 5.30 ROM and the 5.31 correction otherwise.
- **Each instance shares its SD layer and HostFS across ROMs.** Back up before changing ROMs. Use another instance if you want a separate desktop. The supplied ROM and CMOS are kept intact.
- **Sound** defaults to SDL on native Linux and off on WSLg. Choose SDL audio explicitly to try sound on WSLg.
- **HostNet** is initially off. Enabling it lets RISC OS applications use the host's sockets. Only use it with software you trust. Linux under WSL uses the WSL network. A Pi USB Ethernet device does not need a separate DHCP lease for HostNet.
- **Control Bridge** is enabled by default inside the private instance. Disable it if you do not need automation. It is a local Unix socket with full emulator control. Keep the instance directory private and outside the HostFS share.

## Storage and shutdown

`HostFS` inside the instance is shared with the guest. Deleting files in RISC OS can delete the corresponding Linux files. Keep RISC OS filetype suffixes such as `,fff` intact.

SD changes go into `sd.qcow2`. Keep it with its original `card.img`. Back up the entire instance after shutting down. Replacing a used layer with the factory version discards your changes. The launcher refuses a second session on an active layer. Saving settings while it runs changes the next launch only.

### SD backups

Shut down RISC OS and close its emulator window. In Settings choose **Back up SD**. The snapshot directory under `Backups` contains the writable layer and checksums for both the layer and the matching base. Save a copy elsewhere for protection against drive failure. Keep the original base image.

**Restore SD** lists local snapshots. Select one and confirm. Pi4Emu checks both digests, stages a verified copy, creates a safety snapshot of the current layer and then replaces the writable layer. Restore does not roll back HostFS, ROMs or launcher settings. Keep enough free space for the restored layer and the safety copy.

## Command line

Use `pi4emu-linux --download --start` to set up a new instance and boot it with the default settings. An existing desktop is reused without downloading. For offline setup from a portable kit, use `python3 setup-linux.py ~/Downloads/RISCOSPi.5.30.zip ~/Pi4`.

The following examples run from a portable kit. The setup command creates a new directory. Skip it for a desktop you have already created.

```sh
python3 setup-linux.py --download ~/Pi4
python3 settings.py ~/Pi4
python3 pi4.py ~/Pi4 --show
python3 pi4.py ~/Pi4 --mode 1920x1080 --ram 2 --save
```

For local control, use a second terminal. Mouse positions are guest pixels, measured from the top left. Screenshot files must be new. Text entry assumes the UK keyboard layout.

```sh
python3 pi4_control.py ~/Pi4 status
python3 pi4_control.py ~/Pi4 screenshot ~/Pi4-screen.png
python3 pi4_control.py ~/Pi4 move 100 120
python3 pi4_control.py ~/Pi4 connect
python3 pi4_control.py ~/Pi4 run 'Show Boot$Dir'
```

Use `connect` only on a ready, idle RISC OS desktop. It reuses the matching PreDesk module or stages PiControl in HostFS, then loads it through F12. It leaves existing different files untouched and requires no boot changes. The module runs for this session. Use `run` for one non-interactive printable ASCII command of up to 1,023 characters. It returns JSON including return code, output and a truncation flag. After a timeout the command may still execute. Check `status` and use `result` for a late reply. Output is limited to 256 KiB.

Run `python3 pi4_control.py --help` for clicks, double-clicks, drags, typing, pause and resume. The Windows Studio named pipe is separate.

## Rebuilding

The companion source archive includes the QEMU changes, Linux tools, build scripts and the bundled source dependencies used by this build. See `riscos-pi4/linux-x64/BUILD.md` in that archive. The included `linux-x64.patch` contains engine changes relative to the source revision linked above. The Python and shell tools are supplied separately in this folder. See [licences](LICENCES.md) and the factory notices.


## Removable USB sticks

Insert a removable FAT32 USB stick. Up to four sticks can appear on the RISC OS icon bar. Click the drive to open it. Its menu shows access, capacity and free space. Linux can continue to see the stick. **Edits and deletions affect the real files immediately.** Avoid editing a file from both systems at once.

The default is read/write where the Linux mount permits it. Tick **Do not autoconnect USB drives** in Settings before starting to disable USB for this instance. The command-line equivalent is `--usb off`. USB is independent of the Control Bridge. Fixed drives, the system SD card and other filesystem formats are ignored.

Close files in both systems and choose **Dismount** in RISC OS. Wait for confirmation before unplugging. If Linux refuses, close the application using the stick and try again. If power-off is unavailable or the stick has multiple partitions, use the Linux desktop to finish ejection. The launcher never forces unmount. If Linux does not automount the drive, mount it in the desktop file manager. The portable build needs udev, udisksctl and notify-send on the host.

The supplied SDFS overlay and HostFS boot include Pi4USBTask. Existing SDFS users can copy `Pi4USB,ff8` from the application directory to the HostFS share as `Pi4USBTask,ff8`. In RISC OS copy Pi4USBTask to `!Boot.Choices.Boot.Tasks` on the SD drive, then restart. Reserve the name `Pi4USB` at the root of HostFS.

The guest uses direct HostFS file access. Linux reads Fat32FS creation timestamps where the filesystem reports them. When saving a RISC OS type that the filename does not imply, Linux may add a `,xxx` filetype suffix. Keep this suffix when copying files. The RISC OS Filer hides it.

### Windows Subsystem for Linux

Native Linux USB detection requires a Linux block device. For a Windows-owned stick, WSL2 also accepts an explicit `PI4_WSL_USB` environment variable naming an already mounted DrvFS drive root, for example `PI4_WSL_USB=/mnt/d pi4emu-linux --start`. The launcher checks the disk and volume through Windows PowerShell. Its read-only filetype helper obtains creation dates missing from DrvFS. This requires WSL interop and Windows on C:. Dismount releases the guest drive. Use Windows Eject before unplugging. Close the emulator before switching sticks on a shared drive letter.

## CPU06 and display settings

These packages include CPU06 ARM return prediction, register transfer and repeated store optimisations. Both Linux architectures use the same portable memory checks.

- **Display** offers direct updates with proportional scaling, direct updates centred at 1:1 and SDL compatibility. At 1:1 a smaller window still shows the whole desktop with square pixels. Choose **Guest refresh rate** for 60 or 30 Hz.
- **DNS server** defaults to the first IPv4 resolver in /etc/resolv.conf when HostNet is enabled. Choose **Manual IPv4** to specify a server, or **Use SD card** to use the RISC OS settings. Only the supplied image's 192.168.1.254 DNS destination is redirected. If no IPv4 resolver is available, the guest settings apply.
- The corresponding pi4.py options are `--renderer centre`, `--refresh 30` and `--network on --dns manual --dns-address 192.168.1.1`. Substitute your DNS server for the example address.
