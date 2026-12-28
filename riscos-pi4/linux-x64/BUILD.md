# Building Pi4Emu for Linux x86-64

Use a private build directory on a native Linux filesystem. The reference build uses GCC on Ubuntu 24.04, SDL2 and single-threaded TCG. Start with the accompanying source archive. It includes the Pi4 device configuration and pinned QEMU subprojects.

```sh
sudo apt install build-essential git ninja-build pkg-config python3 python3-venv \
  libglib2.0-dev libpixman-1-dev libfdt-dev zlib1g-dev libsdl2-dev
cd Pi4Emu
OFFLINE=1 JOBS=2 bash riscos-pi4/linux-x64/build-linux.sh
```

The resulting engine is `build-pi4-linux/pi4emu-linux`. Place a copy beside the launcher named `qemu-system-aarch64`. That executable name describes the emulated architecture. The host is Linux x86-64. The launcher's `--help` and the control script require Python 3.11 or later. The optional GTK window also requires `python3-gi` and `gir1.2-gtk-3.0`.

For a Git checkout with the changes already applied, omit `OFFLINE=1` on first build to allow QEMU to fetch missing subprojects.

## Profile-guided build

Use a fresh source extraction. The build script checks the original 2 GiB base image. It boots a temporary copy of the bundled factory layer, exercises the Filer, runs fixed-PC ARM loops and uses the resulting GCC profiles for a partial link-time optimisation build. The build leaves the original Ninja graph intact. Never use a live writable layer as factory data.

```sh
cd Pi4Emu
OFFLINE=1 JOBS=2 bash riscos-pi4/linux-x64/build-linux.sh --profile /path/to/card.img
python3 riscos-pi4/linux-x64/check-display.py build-pi4-linux/pi4emu-linux
```

If using the Git tree, supply `riscos-pi4/linux-x64/factory` from the binary kit before training. These files come from the verified 0.1.2 Windows kit. Keep the clean writable layer out of version control. Profile collection depends on the factory Filer layout, an unmodified 5.31 ROM and the original base. An instance created by setup-linux.py has a read-only card.img. Changes to the Filer layout on a user's writable layer do not affect this workflow.

## What changed

- The Linux x86-64 fixed-PC ARM path uses the existing jump-cache, translation and dirty-store optimisations from the Windows engine. The build applies GCC profiling and link-time optimisation selectively.
- The Pi display accepts the DISP pointer service and composites its ARGB sprite onto the console surface after decoding. No pointer pixels are written to guest RAM. This keeps the accelerated Filer tile draw independent of the software pointer's old background.
- After CPU and blitter writes, scanout compares changed rows with the previous console image. SDL presents the affected region. Absolute input and pixel scaling use the same centred viewport.
- The direct renderer polls more frequently for 150 ms after input and slows down in the background.
- The palette is read once per update. Sub-byte modes use least-significant pixels first, RGB565 covers the full range and PPM capture omits alignment padding.
- The Linux launcher enables these behaviours using `PI4_LINUX_CURSOR`, `PI4_WSL_TABLET` and `PI4_SDL_DIRECT`. The compatibility renderer bypasses direct surface presentation.

## Verification

The build runs `studio-sanity.py` to compare ARM execution paths. To compare two Linux executables directly, run `python3 riscos-pi4/linux-x64/cpu-linux.py reference candidate`. These diskless tests use short synthetic loops. `check-display.py` checks every pixel at seven colour depths, including a non-word-aligned image width.

To recreate the Ubuntu package, copy the newly built engine into the portable binary kit as above and run `bash make-deb.sh /path/to/new-package.deb` there. The packaging script requires dpkg-deb, performs no installation and refuses to overwrite its output.


Both package builders use `stage-linux.py`. Include `PiControl,ffa` from `riscos-pi4/windows-studio/studio/` in the binary kit alongside the scripts. The matching assembler source is `PiControl.s` in that directory. To generate an x86-64 RPM from the same kit, install the distribution's rpmbuild tools and run `bash make-rpm.sh /path/to/new-package.rpm`. Both scripts expect GNU/Linux and an unused output filename. They produce unsigned local packages. Neither installs anything.


## Direct USB

Include pi4_usb.py and Pi4USB,ff8 beside pi4.py for all builds, including ARM64. Regenerate the task with sh build-pi4usb.sh and GNU Arm Embedded GCC and binutils. The task is installed on the factory SDFS layer. Supply factory/sd.qcow2 matching the digest in setup-linux.py. Existing instances keep their own SD layer.
