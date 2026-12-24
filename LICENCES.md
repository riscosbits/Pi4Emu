# Pi4Emu 0.1.4 licences and source

## Emulator and Windows tools

Pi4Emu builds on QEMU and Alban Read's RISC OS QEMU A72 work. The QEMU emulator as a whole is licensed under the GNU General Public License, version 2 (GPL-2.0-only). [QEMUâ€™s original licence notes](QEMU-NOTICES.txt) explain the separate terms for individual files and firmware. Preserve the original copyright and licence notices.

Original Pi4Emu Windows launcher, Control Bridge and packaging code is released under the GNU General Public License, version 2 or any later version (GPL-2.0-or-later). The QEMU tree's default for otherwise unmarked source applies to the guest module sources as well. File-specific notices take precedence. The programs come without warranty to the extent permitted by law.

The repository includes the full GPL version 2 text in [LICENSE](LICENSE) and [COPYING](COPYING). [COPYING.LIB](COPYING.LIB) contains the GNU Lesser General Public License version 2.1. In the v0.1.4 Windows ZIP, Pi4-Studio/LICENSE contains the original QEMU notes and Pi4-Studio/COPYING and Pi4-Studio/COPYING.LIB contain the full licence texts.

## RISC OS

RISC OS is owned by RISC OS Developments Ltd. The unmodified BCM2835 5.31 development ROM is from [RISC OS Open](https://www.riscosopen.org/content/downloads/raspberry-pi). See Pi4-531/LICENSE (Apache License 2.0) and Pi4-531/ReadMe.txt in the Windows package. The supplied CMOS settings and writable SD layers have been prepared for Pi4Emu. They include configuration for HostFS, HostNet and GVFill.

The base Raspberry Pi SD image is obtained separately from RISC OS Open or provided locally. The launcher verifies the archive and zero-pads the image to 2 GiB. The desktop applications, firmware and other components retain their own terms. See [RISC OS Open licences](https://www.riscosopen.org/content/documents/licences) and the notices on the SD. The emulator boots the ROM directly and does not execute the Raspberry Pi GPU boot firmware.

## Windows runtime libraries

The Windows ZIP includes the individual notices in Pi4-Studio/licenses. These cover bzip2, Capstone, GCC runtime libraries and runtime exception, gettext, GLib, libffi, libiconv, libpng, libslirp, ncurses, PCRE2, pixman, winpthreads, zlib and Zstandard. The DLLs remain separate and can be replaced with compatible versions. Keep their notices and any source required by their respective licences when redistributing.

## Source for this version

* [Pi4Emu v0.1.4 source](https://github.com/riscosbits/Pi4Emu/tree/v0.1.4) includes QEMU, Windows tools, guest modules and build scripts. See [the Windows build guide](https://github.com/riscosbits/Pi4Emu/blob/v0.1.4/riscos-pi4/windows-studio/BUILD-Studio.md).
* [Release assets](https://github.com/riscosbits/Pi4Emu/releases/tag/v0.1.4) include Pi4Emu-v0.1.4-Runtime-Sources.zip. This contains original [MSYS2 source packages](https://repo.msys2.org/mingw/sources/) and signatures for GLib 2.86.3-1, gettext 0.26-2, libiconv 1.18-1 and ncurses 6.5.20250927-2. Each source package includes the MSYS2 build recipe and patches.

* [Linux software notices](riscos-pi4/linux-x64/LICENCES.md) accompany the Linux packages. The release includes the corresponding Pi4Emu-v0.1.4-Linux-Sources.tar.gz archive, with pinned subprojects. See the [Windows build guide](riscos-pi4/windows-studio/BUILD-Studio.md) for the Windows source snapshot.

## ARM64 source kits

The [0.1.4 release](https://github.com/riscosbits/Pi4Emu/releases/tag/v0.1.4) includes Pi4Emu-v0.1.4-Windows-ARM64-Sources.zip and Pi4Emu-v0.1.4-CM5-kit.zip. Each contains the pinned 0.1.3 source base, port patches, build instructions and licensing information. Windows ARM64 uses its own runtime sources.
