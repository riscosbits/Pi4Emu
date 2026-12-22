# Pi4Emu CPU 03

Pi4Emu 0.1.2 includes CPU 03. The build uses the portable x64 target, one TCG execution thread and fixed-PC ARM translation. The CPU changes are independent of the guest resolution.

## Performance on the development PC

The paired comparison used an Intel Core i3-4130T. Each case ran the same ARM instruction stream on each engine. One guest was paused while the other ran. Figures are medians of four timed intervals, in millions of loop iterations per second. Higher is faster.

| Workload | v0.1.1 | CPU 03 | Throughput change |
| --- | ---: | ---: | ---: |
| Branch to a subroutine and return | 66.16 | 75.13 | +13.6% |
| Conditional arithmetic, stack save and return | 28.90 | 33.57 | +16.2% |
| Store and load data on a page containing code | 4.96 | 10.92 | 2.20Ã— |

These figures measure specific instruction sequences. They do not predict frame rates or a whole-desktop multiplier. The third case deliberately keeps data and translated code in the same 4 KiB page.

A separate RISC OS 5.31 BASIC workload at 1440Ã—900 varied with Windows load. For the selected build, the three wall times were 3.597, 1.230 and 1.822 seconds, compared with 2.034, 2.282 and 2.019 seconds for v0.1.1. The first two used the same compiled code before assertion path cleanup. The median improved from 2.034 to 1.822 seconds. One candidate run was slower than either corresponding release run. The 1080p guest timings also varied, so no general application or frame-rate gain is claimed.

## Changes and safeguards

- Ordinary fixed-PC ARM branches use an aligned comparison of destination flags. Branches that switch to Thumb still go through the regular lookup. FP control and mode changes terminate translation separately.
- Aligned 32-bit stores with a valid RAM mapping and only the dirty flag avoid a general two-page lookup. The emulator still tracks display and migration writes, invalidates changed code and handles watchpoints, I/O and misalignment through the established paths.
- The Windows execution thread can reject writes outside translated code lines before reading the dirty-code bitmap. MinGW caches the address of the registered RCU record in Windows thread-local storage. A failed cache allocation uses the normal accessor.
- Timer dispatch avoids a redundant wake-up when a virtual timer rearms on the same Windows thread. Empty plugin event lists skip an unnecessary callback. The MinGW profile generator keeps Windows socket exception handling out of the profiling pass.

## Verification

Automated, isolated checks covered the following behaviour.

- The ARM reference and packaged candidate produced the same 8,952 bytes. The payload covers flags, stack operations, ARM/Thumb transitions, floating-point control changes, collisions and self-modification.
- The remapping test verified page changes, cache maintenance and conditional software interrupts.
- A private RISC OS 5.31 guest booted at 1920Ã—1080, 32 bpp, with 2 GB. The Control Bridge loaded two modules through HostFS. The four mask, alpha, opacity and font output checksums matched v0.1.1. The SD was dismounted after the run.
- The checks used headless guests and private SD overlays. Windows presentation, physical mouse feel and live network traffic were outside this verification. One profiling-only boot timed out waiting for the bridge. A fresh boot with a longer initial wait completed. The packaged engine passed with the normal wait.

## Reproducing the CPU comparison

Run from riscos-pi4/windows-studio using Windows Python 3.10 or newer. Supply the executable paths from the installed Pi4-Studio directory. Both executables need the runtime DLLs beside them.

    python studio-cpu.py "C:\Pi 4 Emu\Pi4-Studio\qemu-pre-CPU-03.exe" "C:\Pi 4 Emu\Pi4-Studio\qemu-system-aarch64.exe"

Use studio-sanity.py with the same two arguments for the correctness check. Its two engines use different CPU modes to validate the optimised path. Use studio-cpu.py for timing.

## Source

Check out the v0.1.2 tag. Follow riscos-pi4/windows-studio/BUILD-Studio.md. The compiled engine used fresh desktop and CPU profiles, with no processor-specific instruction requirements. Exact timing depends on the compiler profile and host load.

Original engine SHA-256

    4a57af59c952805fdb39aaef14e65c89e428613eca692fa2f38c47c87ebf931e

Updated engine SHA-256

    e6a877b7f9bbe4922511ac51927d9e2016a4c79106f2ca976eadfe92e5dd21f8
