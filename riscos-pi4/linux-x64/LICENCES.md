# Licences for Pi4Emu 0.1.3 for Linux

Pi4Emu builds on QEMU and Alban Read's RISC OS QEMU A72 work. The emulator as a whole is under GNU GPL version 2. See [COPYING](COPYING), [COPYING.LIB](COPYING.LIB) and [QEMU-NOTICES.txt](QEMU-NOTICES.txt). The original notices in individual source files and third-party directories apply. New Linux launcher, packaging and test scripts are under GPL version 2 or later as indicated in their headers.

The corresponding source kit is `Pi4Emu-v0.1.3-Linux-Sources.tar.gz`. It contains the modified source and build instructions. The original tree is [Pi4Emu 0.1.2](https://github.com/riscosbits/Pi4Emu/tree/16518e4a881e029c5e361d724ed2f076290c4c1b). The labelled Linux preview includes additional changes. The system provides GTK, SDL2, GLib, libfdt, pixman and zlib at runtime. Their respective package notices apply.

The unmodified 5.31 development ROM is from RISC OS Open. RISC OS is owned by RISC OS Developments Ltd. See `factory/LICENSE` (Apache License 2.0), `factory/ReadMe.txt` and the original distribution notes in `factory/LICENCES.md` for details on the supplied media. The original Windows release notes cover Windows components outside this package as well. The 5.30 SD base must be obtained separately from RISC OS Open or provided locally. Applications and firmware on that image retain their own terms.

The software comes without warranty to the extent permitted by law.


The included PiControl module is from the same Pi4Emu tree. Its assembler source is in `riscos-pi4/windows-studio/studio/PiControl.s` in the corresponding source archive.
