# Building the Windows Pi 4 Studio

The Studio changes are already in this tree. Run from the repository root.

Build in an MSYS2 MinGW64 shell with the project's Windows dependencies, GCC, G++, Python 3.10 or newer, Ninja, pkg-config, GLib, pixman, Capstone, slirp, zlib, Direct3D headers and import libraries. Make the QEMU Meson subprojects available to configure. The local build used dtc, keycodemapdb, berkeley-softfloat-3 and berkeley-testfloat-3. Keep the separate build directory directly below the source root or next to it. Use paths without spaces for the build tree.

In a MinGW64 shell, configure the build as follows.

```bash
KIT="$PWD/riscos-pi4/windows-studio"
mkdir build-pi4-studio && cd build-pi4-studio
../configure --target-list=aarch64-softmmu --enable-plugins --disable-vvfat \
  --disable-werror --disable-gtk --disable-sdl --disable-vnc \
  --disable-docs --disable-guest-agent --enable-capstone \
  --disable-spice --enable-slirp --enable-dx11 --enable-fdt=internal \
  --disable-debug-info --disable-tools --disable-user --disable-rust
```

## Straight build

The source optimisations work without compiler training. A normal Ninja build is supported. For the additional optimisation settings without profiling, run the following from the configured build directory.

```bash
python "$KIT/studio-optimize.py" plain
ninja -j2 -f pi-studio-plain.ninja qemu-system-aarch64.exe
```

## Profile-guided build with link-time optimisation

Use the same compiler, build directory, source, generated headers and paths throughout. The generator derives a second Ninja file from the Windows Meson graph. It selects ARM, TCG, memory and device code for -O3 and applies LTO across the hot execution and device paths. It keeps the target instruction set portable. Paths to the profile directory must be native Windows paths as resolved by MinGW Python.

Set ROM, CMOS and CARD to the matching local Pi 5.31 ROM, prepared CMOS and disposable QCOW2 card with a working backing chain. This setup uses the Pi 4 development ROM layout with CMOS at 0x510000, reversed display order and the HostNet module. Keep the matched runtime DLLs on PATH.

```bash
python "$KIT/studio-optimize.py" train
ninja -j2 -f pi-studio-train.ninja qemu-system-aarch64.exe
python "$KIT/train-studio.py" ./qemu-system-aarch64.exe "$ROM" "$CMOS" "$CARD"
python "$KIT/studio-optimize.py" lto
ninja -j2 -f pi-studio-lto.ninja qemu-system-aarch64.exe
```

The training executable writes coverage data and is slow. Only use the final executable for normal sessions. Training runs a private headless desktop using temporary SD writes and HostFS, and supplies mouse input after 175 seconds. Adjust `--seconds` for local boot speed. To capture the training session, use `--save-frame desktop.ppm` with a new filename. The training workload can change the profile with different ROMs, timing, hardware and SD contents. It does not produce bit-identical builds. The script uses Windows sockets for the guest's HostNet service. Run with a trusted local guest.

A clean profile directory is required when collecting fresh data. Keep previous profiles separate. For an incompatible compiler or changed sources, regenerate the profile or use the plain build. If the compiler lacks LTO support, use `release` in place of `lto` in both commands after training. A later invocation of plain Ninja can replace this executable with the baseline configuration.

## Build and optimisation notes

### CPU paths to inspect

* The Win64 fast jump is limited to fixed-PC A32, single-threaded execution and 4 KiB target pages. It validates the destination PC, packed flags and cflags, and cs_base including nonzero FP vector settings. The two allowed exits are ordinary branches eligible for chaining and DISAS_JUMP writes to PC. They inherit the source block's execution context except for interworking, so both check the live Thumb flag, including BLX immediate. Writes to FPSCR or FPEXC force a fresh lookup, as do changes of execution mode. Keep any new context-changing exit out of this path. A32 LDM permits the base in the destination list only without writeback.
* An aligned little-endian word store with an exact TLB_NOTDIRTY match and no slow flags still calls notdirty_write. Page summaries belong to the execution thread. Only a proven miss on translated code can skip the code bitmap check. Retain both atomic display and migration dirty marks. Code writes still take the precise invalidation path.
* MinGW uses a native Windows TLS slot to cache the address of each registered thread's original RCU reader record. Early access and allocation failure use the original accessor. Keep the coroutine barriers and preserve the Windows last-error value on lookup.
* The Windows main loop recomputes deadlines before polling. During timer dispatch it avoids waking itself for its own non-icount virtual timers. Notifications from other threads and instruction-counting deadlines remain active. An empty plugin discontinuity list skips the PC callback.
* The fixed-PC A32 SVC path records the normal exception state and uses an unlinked exit. The execution loop handles the pending exception before another interrupt or lookup. This avoids a host stack unwind on each eligible SWI. The conditional SWI loop in `studio-map.s` checks exception return, saved state and flags.

* The launcher selects `raspi4b-4k`, `raspi4b-4k-4g` or `raspi4b-4k-8g`, `cortex-a72,aarch64=off,x-tcg-fixed-pc=on` and `tcg,thread=single`. The opt-in flag is defined in `target/arm/cpu.c`. Compare with the same 4 KiB machine and the flag omitted to isolate fixed-PC changes. The other optimisations remain enabled in that comparison.
* In `target/arm/tcg/translate.c`, `gen_a32_cached_jump` checks the current jump cache for returns and cross-page branches. A destination must match the virtual PC, execution state, cluster and translation flags. The fallback still handles misses and changes of state. Keep the generated hash consistent with `tb_jmp_cache_hash_bits` in `accel/tcg/tb-hash.h` and the entry layout in `accel/tcg/tb-jmp-cache.h`.
* `tcg_gen_try_cv_i32` connects the ARM arithmetic paths to the x86-64 backend. Subtraction needs ARM's no-borrow carry convention. The included payload covers signed overflow and unsigned carry boundaries.
* `accel/tcg/cputlb.c` and `accel/tcg/tb-maint.c` handle address translation and code invalidation. In particular, the direct synchronised flush assumes all vCPUs share one TCG thread. Keep the parallel and instruction-counting guards intact.
* The register checks in `target/arm/helper.c` work because a zero HCR stays zero, and computing its effective value cannot turn on TPCP. The early HSTR check in `target/arm/tcg/op_helper.c` omits only that trap when no HSTR bit is set. The other permission checks remain active.

## Optional targeted checks

Run the offscreen Direct3D check from the patched source root. It creates a WARP device with no interactive window. Leave DX11_NO_DAMAGE unset.

```bash
g++ -std=c++17 -I. -O1 "$KIT/studio-draw.cpp" -o cpu-draw.exe \
  -ld3d11 -ldxgi -ld3dcompiler -lwindowscodecs -lole32 -lshell32 -lz -luuid -lgdi32
./cpu-draw.exe
g++ -std=c++17 -I. -O2 "$KIT/studio-moves.cpp" -o gpu-moves.exe \
  -ld3d11 -ldxgi -ld3dcompiler -lwindowscodecs -lole32 -lshell32 -lz -luuid -lgdi32
./gpu-moves.exe
python "$KIT/studio-sanity.py" "$CONTROL" "$CANDIDATE"
```

The moves check uses the Windows graphics adapter offscreen. Use `./gpu-moves.exe warp` to use the software renderer instead. It compares overlapping copies, intervening ARM edits, the CPU shadow and Direct3D readback at 1080p and 4K. The reported time covers simulated scrolling and texture updates only. Guest execution, window composition and display synchronisation are outside the measurement.

Set CONTROL to the previous Windows Pi4-CPU executable and CANDIDATE to the new executable. The ARM payload compares observable register, status, memory and self-modifying code results. It deliberately collides two functions in the same jump-cache slot. Ignore the printed loop rate because the reference and candidate CPU flags differ.

The correctness payload also runs the same address as ARM and Thumb, with immediate and register BLX, and switches FPSCR between scalar and vector settings around a VFP instruction. The vector case exercises undefined instruction return on the A72.

For a speed comparison on Windows, run `python "$KIT/studio-cpu.py" "$CONTROL" "$CANDIDATE"`. Both builds use the launcher's fixed-PC settings, with no ROM, SD or network. It alternates paused guests and reports the median of four samples for each loop. Each trip measures one subroutine call, stack save/restore, or store and load on a page containing translated code. Rates are specific to those instruction streams. Measure desktop performance separately.

From this directory, using native Windows Python and a MinGW64 shell with LLVM on PATH, optional focused checks are available. The high-memory check requires the same free TEMP disk space as the 8 GB guest. The DMA trace contains rectangle coordinates and pitches. The replay builds a synthetic framebuffer with no user pixels.

```bash
clang --target=armv7a-none-eabi -c studio-map.s -o studio-map.o
llvm-objcopy -O binary --only-section=.text studio-map.o studio-map.bin
python studio-map.py "$(dirname "$CANDIDATE")"
python studio-highmem.py "$(dirname "$CANDIDATE")"
python replay-dma.py studio-dma-fixture.txt "$CANDIDATE"
```

### Memory and execution changes

* The 4 GB and 8 GB boards retain the BCM2838 device aperture. The high 4 GB region is a separate alias above the 32-bit boundary. Where the DTB supports 64-bit addresses, split the upper region into 2 GB entries for single-cell size fields. Firmware still needs its own high-memory support.
* The Windows file-backed mode requires both RISCOS_PI4_TEMP_RAM=1 and a private memory-backend-ram object with reserve=off. The launcher passes these together. The implementation uses [exclusive file creation](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createfilew), [sparse files](https://learn.microsoft.com/en-us/windows/win32/fileio/sparse-files) and [mapped views](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-mapviewoffile).
* The fixed-PC CPU path keeps a second translation in each jump-cache slot. A conservative per-group filter skips only groups that cannot contain the page. Both the target and preceding page are considered. The owner alone adds bits and resets them when clearing a whole group. Cross-thread removal can only leave redundant bits.
* The physical page summary marks every 64-byte range overlapping a block. A two-page block covers the whole summary. Only the single-threaded path uses this to skip the exact locked byte bitmap for proven misses. Self-modification, tracing and dirty flags remain active.
* Cache maintenance checks the live EL2 trap bits when necessary. EL0, fine-grained traps and unrecognised operations keep the normal path. The fast broadcast handles a running single-threaded vCPU inline, with the usual RCU walk and locks.
* The 2D BCM2835 DMA path maps RAM spans and preserves row order for overlapping rectangles. Its fallback handles non-RAM or unsupported transfers. The DX11 test exercises input transforms, letterboxing and framebuffer damage on an offscreen device.

## Windows launcher, guest module and local control bridge

* With ordinary Windows RAM the DX11 frontend can query changed pages. The monitor backs off for 250 ms on large changes and periodically checks the framebuffer. Full copy and temporary file memory opt out. Input and screen damage share the same proportional viewport.

Use 64-bit Windows PowerShell with .NET Framework 4.8 from this directory. The build uses the framework C# compiler. To rebuild the optional RISC OS module, supply a directory containing clang.exe, llvm-readobj.exe and llvm-objcopy.exe. Omitting -Llvm embeds the supplied byte-identical PiControl,ffa. The script checks the module digest after either route.

```powershell
.\studio\build.ps1 -Llvm 'C:\Program Files\LLVM\bin'
```

Keep Pi4.exe and Pi4Control.exe together next to the existing State, Persistent-kit, Pi4-531 and HostFS directories. Put the QEMU executable and matched DLLs and licences inside Pi4-Studio. Keep the original Pi ROMs, SD base and licences. The launcher treats the base image as read-only and keeps writable changes in QCOW2 overlays.

The bridge uses a Windows named pipe with an explicit owner ACL. The client also speaks [MCP over stdio](https://modelcontextprotocol.io/specification/2025-06-18/basic/transports). Only the private QMP transport accesses the host-side vmchannel properties. No debugging socket is opened. The RISC OS module uses callbacks for OS_CLI, claims WrchV temporarily for output and queries the DRAM count with OS_Memory. See the RISC OS PRM on [vectors](https://www.riscos.com/support/developers/prm/softvecs.html), [program environment](https://www.riscos.com/support/developers/prm/progenv.html) and [memory management](https://www.riscos.com/support/developers/prm/memman.html).

The QEMU changes are supplied as patches to the linked upstream tree under the terms of the corresponding files. The kit excludes user ROMs, SD cards, saved sessions, HostFS data, profiling counters and Windows binaries. The included guest module has its assembly source alongside it.

### Private offline test system

The launcher package carries two local QCOW2 templates. Do not substitute a live profile. The ordinary clean template has the PreDesk PiControl module and HostNet startup. The offline template moves the binary out of PreDesk and uses RMEnsure to load PiControl only once without requesting sockets. A second automatic load can interrupt a client command. `Lab.cs` checks the offline digest before boot. Private sessions drive the bridge directly inside the client, without binding a named pipe. An unnamed Windows job object owns the private QEMU process.

To prepare a replacement offline template, use a separate, new directory containing the known clean template in `Persistent-kit`, the matching `Pi4-531` folder, the `Pi4-Studio` runtime and the original base SD at its backing path. From this directory build the helper below. Supply the private directory as `$fixture`. The preparation boot enables host sockets and edits only a copy of the known clean overlay via guest commands. This step is unnecessary if using the supplied offline template.

```powershell
$csc="$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
& $csc /nologo /optimize+ /platform:x64 /codepage:65001 /r:System.Web.Extensions.dll /r:System.IO.Compression.dll /r:System.Drawing.dll /r:System.Windows.Forms.dll /resource:studio\bin\PiControl.bin,PiControl "/out:$fixture\prep.exe" /main:PrepareLab studio\*.cs studio-labprep.cs
& "$fixture\prep.exe"
```

Check the guest copy and the printed digest. Time stamps change the checksum on a fresh preparation. Install the verified `Lab.qcow2` under `Persistent-kit\Pi4-Studio-lab.qcow2` in a new installation and set the corresponding digest in `studio\Lab.cs` before rebuilding the launcher. Keep these local overlays and their backing files private.

### Internal module layout for new desktop SD images

Follow [the boot preparation guide](../boot/README.md) when converting a
copy of the 0.1.4 desktop template. Keep the original release inputs and
the separate offline lab image intact. Use `!Boot.Resources.Pi4Boot` for
subsequent module updates on the converted desktop image.

### Windows 0.1.4 release

The Windows x64 update replaces only the engine. The launcher, bridge,
runtime DLLs and factory overlay are unchanged from v0.1.3. To reconstruct
the measured engine source, start at v0.1.3 and apply `Fullscreen.patch`
then `CPU04-Windows.patch` from the Windows update ZIP. Use the profile
build instructions in this guide. The v0.1.4 tag also includes the ARM64-specific
changes. See [the performance report](../Performance.md).

For Windows ARM64 use `Pi4Emu-v0.1.4-Windows-ARM64-Sources.zip` from
the release. It includes the pinned source base, patches, runtime sources
and the native ARM64 build instructions. The v0.1.4 checkout already
contains the ARM64 engine changes. For an ARM64 launcher built from this
checkout, use a separate tree and apply the launcher changes with
`git apply riscos-pi4/windows-studio/Windows-ARM64-launcher.patch` before
running the Studio build. Keep the standard launcher for x64.

### Windows 0.1.3 release

The source tag v0.1.3 combines the ports. The Windows release was built
from the v0.1.2 engine with the HostNet DNS and Direct3D Menu key changes.
For that precise source, extract a clean copy of the v0.1.2 tag and run
`git apply /path/to/Pi4Emu-v0.1.3-Windows.patch` from its root. The patch
is included in both Windows ZIPs. It also covers the launcher and guide.
The earlier GPL text change and README edit did not affect the engine.

Use the 0.1.2 CPU and graphics build procedure below. Set the compiler
option `-ffile-prefix-map` for local source paths or use relative paths
for diagnostic strings. Run `studio/build.ps1` to build the launcher and
Control Bridge. The original libraries, ROM and clean SD layers are
unchanged. Use a fresh extraction when testing the complete ZIP.

### Windows 0.1.2 release

Use the v0.1.2 source tag. Build the engine with the CPU, graphics and training
steps above. Build both .NET applications with `studio/build.ps1` and run
`studio-help.ps1 -Portable` with PowerShell 7 to generate the user guides.
The launcher uses .NET Framework 4.8 and its built-in ZIP support.

To test a rebuild, extract the public v0.1.2 Windows ZIP into a fresh folder.
Replace Pi4.exe and Pi4Control.exe with the outputs from studio/bin. Replace
Pi4-Studio/qemu-system-aarch64.exe with the new engine, retaining compatible
DLLs. Use the published templates, CMOS and ROM without modifying the
original download. Pi4-portable.txt selects portable mode. On first start
the launcher can fetch the official archive or read a local copy. CardSetup.cs
pins the original archive hash and Machine.cs pins the resulting card hash.
The offline lab needs the same base card. Set it up with Pi4.exe first.

The v0.1.2 download uses the v0.1.1 clean overlays, with SHA-256 digests
`af0292b08e5cac6d6c4eed41065ef5c7dfaaa5065c5824a8e5a1e2cfc2bad2c8` (normal)
and `c4e750423336bde4bf28956e2facb34d8256d7c9833bd14631f10afc3af03be9`
(offline lab). The historical bundle-sd.py and bundle-update.py scripts
describe older releases. Those binaries have been retired.

### Historical Windows 0.1.1 release inputs

The portable package used the original 0.1.0 Windows ZIP as its source
for the unmodified files. Run `bundle-update.py` as shown in the repository
README. The inputs directory contains exactly the following release inputs
that the script reads.

* `qemu-system-aarch64.exe` is the tested Windows build with Graphics 02.
* `clean.qcow2` supplies both the first writable SD and the clean ROM
  import template. `lab.qcow2` supplies the offline Control Bridge template.
* `Pi4Control.exe` is built by `studio/build.ps1` after setting the new
  portable lab digest in `studio/Lab.cs`. The desktop launcher is unchanged.

For each SD start from a new copy of the corresponding 0.1.0 portable
template in an isolated guest. Keep the original boot scripts. Build
GVFill from `../blitter/blitmod.s` following the blitter build instructions.
Use `../hostnet/upgrade-hostnet.py` and the original HostNet 6.00 module
for the 6.01 standalone fix. Copy the two modules via HostFS to
`SDFS::0.$.Pi4Boot.GVFill` and `SDFS::0.$.Pi4Boot.HostNet`, retaining
filetype FFA. Read both back to verify their SHA-256 digests, dismount
the SD and stop the guest. Test a copy so the release templates stay clean.
The offline lab keeps networking disabled. Verify the portable lab using
`studio-lab-check.py` with the rebuilt client.

The original inputs can also be recovered from the corresponding Windows
release. Extract the two templates from `Persistent-kit` and rename them
as above. Rebuilding changes timestamps. After validating a new build,
update the pinned release digests before packaging. The embedded
`Pi4-Studio.patch` covers the earlier Windows port. `Pi4Emu-v0.1.1.patch`
contains the changes from the repository's v0.1.0 tag.

### Local package notes

* The private Windows kit carries the matching development ROM, its notices and two clean overlays. Keep the separate 2 GiB base card. The launcher supplies its absolute path explicitly and requests a read-only raw backing node. The portable marker selects this layout. The `studio-portable.py` tool accepts only the two original template digests, clears the original backing name and writes the relative name `card.img` in a new copy. Recalculate both the template and portable digests when preparing different templates.
* The local release uses the compiled code from the last full profile run. The unsigned build embedded the absolute compiler source directory in 2,394 header assertion strings. The guarded `studio-paths.py` packaging step substitutes a same-length project identifier in read-only data and updates the PE checksum. Every other section is checked byte for byte. For a fresh build use GCC's `-ffile-prefix-map` with the absolute source root instead. That one-off script will deliberately refuse a different executable.
* Run `studio-help.ps1` with PowerShell 7 to build the HTML from `Studio-guide.md`. Run again with `-Portable` for the separate guide. The launcher itself needs neither PowerShell 7 nor Python.
* `studio-lab-check.py path/to/Pi4Control.exe` opens the private stdio client, checks guest commands, transfers a 256-byte file and looks up a ROM symbol. It leaves the resulting test files under that installation's `State\Labs`. Use an isolated copy. `studio-step.cs` and `studio-link-check.cs` are separate development entry points. Compile either with the framework references from `studio/build.ps1`, the launcher sources and `/main:StepCheck` or `/main:LinkCheck`. The link check writes a new shortcut beside the test executable and leaves existing shortcuts alone.
