# Pi4Emu for Linux x86-64

Pi4Emu 0.1.4 runs RISC OS 5.31 on the emulated Raspberry Pi 4. Linux has its own GTK settings window, SDL display and local control socket.

## Installation

Use one package. Run the appropriate command from the folder containing the download. Both installers add **Pi4Emu Linux** to the application menu. Start it as your normal user with `pi4emu-linux`. The packages are unsigned. Verify them against the supplied SHA-256 list before installing.

| Platform | Installation |
| --- | --- |
| Ubuntu 24.04 x86-64 | `sudo apt install ./Pi4Emu-v0.1.4-Linux-x64.deb` |
| Fedora x86-64, experimental | `sudo dnf install ./Pi4Emu-v0.1.4-Linux-x64.rpm` |
| Manual installation | Extract `Pi4Emu-v0.1.4-Linux-x64.tar.gz` on Linux and start `./Pi4Emu` in the extracted directory. |

Ubuntu 24.04 under WSL2 is the tested runtime. The binary requires glibc 2.38 or later, Python 3.11 or later, GLib, pixman, zlib, libfdt and SDL2. The settings and first-run windows require GTK 3 and Python GObject bindings. Debian 13, Linux Mint 22 and Ubuntu 26.04 are possible DEB targets. They have not been tested here. The Fedora RPM has been checked as a package only. Debian 12 and Ubuntu 22.04 require a separate build. The host needs x86-64. The aarch64 name of the executable identifies the guest.

## First launch

Use Ubuntu 24.04 x86-64 or a compatible distribution. Keep the installation and writable data on a Linux filesystem. Allow at least 3 GB for the desktop plus additional space for your files. The guest starts with 2 GB of RAM.

1. Obtain the original `RISCOSPi.5.30.zip` from [RISC OS Open](https://www.riscosopen.org/content/downloads/raspberry-pi). Leave it compressed. A matching clean 2 GiB Pi4Emu `card.img` also works.
2. Open **Pi4Emu Linux** from the application menu or run the portable launcher.
3. Choose the SD file. The installer checks its SHA-256 digest, prepares a read-only base and adds the clean writable layer, CMOS settings and bundled RISC OS 5.31 ROM. It leaves the original file alone.
4. Select **Save and start**. Shut down RISC OS before closing the window. To run with saved settings, choose the menu's start action or run `./Pi4Emu --start` from the portable folder.

For a portable installation on Ubuntu 24.04 these packages supply the runtime and optional settings interface.

```sh
sudo apt install python3 python3-gi gir1.2-gtk-3.0 libsdl2-2.0-0 libfdt1 libglib2.0-0t64 libpixman-1-0 zlib1g
```

Each installer places its files under `/usr/lib/pi4emu-linux-preview`. Its command is `pi4emu-linux`. The default desktop for either installation is `~/.local/share/Pi4Emu/default` or the equivalent under `XDG_DATA_HOME`. Use `--instance /path/to/desktop` to open a different private folder.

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

The following examples run from a portable kit. The setup command creates a new directory. Skip it for a desktop you have already created.

```sh
python3 setup-linux.py ~/Downloads/RISCOSPi.5.30.zip ~/Pi4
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

Use `connect` only on a ready, idle RISC OS desktop. It places the verified PiControl module in HostFS if absent and types its load command through F12. It leaves existing different files untouched and requires no boot changes. The module runs for this session. Use `run` for one non-interactive printable ASCII command of up to 1,023 characters. It returns JSON including return code, output and a truncation flag. After a timeout the command may still execute. Check `status` and use `result` for a late reply. Output is limited to 256 KiB.

Run `python3 pi4_control.py --help` for clicks, double-clicks, drags, typing, pause and resume. The Windows Studio named pipe is separate.

## Rebuilding

The companion source archive includes the QEMU changes, Linux tools, build scripts and the bundled source dependencies used by this build. See `riscos-pi4/linux-x64/BUILD.md` in that archive. The included `linux-x64.patch` contains engine changes relative to the source revision linked above. The Python and shell tools are supplied separately in this folder. See [licences](LICENCES.md) and the factory notices.
