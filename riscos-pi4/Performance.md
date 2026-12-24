# Pi4Emu 0.1.4 performance on Windows x64

These measurements compare the Windows x64 CPU 04 engine with the previous engine including the full-screen fix. The optimisation is independent of screen resolution and requires no RISC OS changes.

## What changed

ARM programs often keep writable data on the same page as instructions. The emulator has to detect writes that might change instructions it has already translated. In RISCOSmark the processor loop writes to nearby data on every iteration. Repeatedly checking for changes to code consumed a large part of its runtime.

The emulator now remembers which bytes in each half of a 64-byte region are known to be data. It checks the current RAM mapping, write permissions, translated-code coverage and dirty tracking before using that information. It still performs each write. A new translation on the page cancels the byte information, even when the new code is on an already translated line. Stores that might change instructions, I/O, watchpoints, unaligned stores and unrecognised cases use the existing handlers.

The change applies to ordinary ARM code. The executable contains no benchmark detection. Guest clocks and device timing are unchanged. The compiler profile was trained with desktop operations, graphics, BASIC and ARM workloads.

## Results on the development PC

The same unmodified RISCOSmark 2.04 ran on an Intel Core i3-4130T at 2.90 GHz. Each automated run used a separate copy of a RISC OS 5.31 desktop with 4 GB, 1920 Ã— 1080 at 32 bpp, 30 Hz presentation, Direct3D, sound, HostNet and the Control Bridge. The reference executable was the previously installed Windows x64 build including the full-screen fix.

RISCOSmark compares processor counts with 177,868 on a 202 MHz StrongARM RiscPC. The percentages on the full reports are whole numbers as displayed by the application.

| Test | Previous | CPU 04 | Change |
| --- | ---: | ---: | ---: |
| Processor, full suite | 120,890 (67%) | 503,695 (283%) | 4.17Ã— |
| Memory | 7,635 | 8,918 | +16.8% |
| Rectangle copy | 5,998 | 6,567 | +9.5% |
| Icon plotting | 14,409 | 13,382 | -7.1% |
| Draw path | 4,687 | 8,825 | +88.3% |
| Draw fill | 1,126 | 1,570 | +39.4% |
| HD read (KB/s) | 575,873 | 648,871 | +12.7% |
| HD write (KB/s) | 321,254 | 353,380 | +10.0% |
| FS read | 708 | 1,106 | +56.2% |
| FS write | 884 | 1,046 | +18.3% |

Each row is from one full run per build. Load from Windows and other processes can affect the results. The earlier user report was 36%. The baseline here is a rerun of the original executable with the same test configuration. The HD tests use cached guest data and do not represent physical disk throughput. These numbers apply to this Windows x64 system. A single pass cannot establish a general desktop speedup.

## Processor repeatability

For a separate five-run check, the timed routine from RISCOSmark ran with the same BASIC program length and DIM layout. The table uses raw counts, with the median comparison rounded to the nearest percentage point.

| Run | Previous | CPU 04 |
| --- | ---: | ---: |
| 1 | 107,666 | 312,359 |
| 2 | 118,840 | 456,390 |
| 3 | 113,927 | 545,098 |
| 4 | 117,459 | 571,268 |
| 5 | 115,495 | 505,831 |
| Median | 115,495 (65%) | 505,831 (284%) |

With a separate ARM64 emulator running in the background, the full-suite CPU result on this same build was 230%. At 1920 Ã— 1080 and 30 Hz the five processor-only checks under that load gave 210%, 187%, 166%, 216%, 197%. At 1440 Ã— 900 and 60 Hz they gave 211%, 217%, 240%, 241%, 227%. The guest display in these tests ran at 32 bpp.

## Masked sprites and fonts

The 16-colour masked icon result was lower in the full suite. Repeating the same RISCOSmark icon routine five times per build at 1920 Ã— 1080 gave these plot counts.

| Engine | Run 1 | Run 2 | Run 3 | Run 4 | Run 5 | Median |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Previous | 15,939 | 14,515 | 16,731 | 16,351 | 15,023 | 15,939 |
| CPU 04 | 14,460 | 14,550 | 14,818 | 14,911 | 14,671 | 14,671 |

The median fell 8.0%. This workload needs colour conversion, which RISC OS handles through SpriteExtend. The direct GVFill path handles eligible 32-bit sprites. The cause of the timing difference remains open.

In the separate PaintProbe check at 1920 Ã— 1080, 2 GB and 60 Hz, all four rendering checksums matched. Across three trials, the median time for 1,500 Homerton.Medium text draws fell from 70 to 67 centiseconds. The 32-bit binary mask, alpha and half-opacity tests took 1â€“3 centiseconds each on both builds. The timer resolution is too coarse to draw a conclusion about small differences there.

## Independent checks

The same diskless ARM code ran on the original and updated engines. Each result is the median number of host vCPU thread cycles per loop over four alternating intervals. Lower is faster.

| Workload | Previous | CPU 04 |
| --- | ---: | ---: |
| Subroutine call and return | 55.08 | 55.57 |
| Stack operations and conditional arithmetic | 114.26 | 117.18 |
| Store and load on a page containing code | 471.54 | 164.54 |
| Stores to alternating data areas near code | 19,474.18 | 3,766.02 |
| Loop with changing values on every store | 51,155.42 | 10,972.63 |

Results depend on the amount of time an application spends writing data near translated instructions. The two memory-heavy loops improved by 5.17Ã— and 4.66Ã— respectively. Ordinary calls and stack operations were about 1% and 3% slower in this comparison.

The original engine and CPU 04 produced identical results for all 8,980 bytes of the ARM correctness test. That covers two areas of data turned into code and subsequent byte and halfword changes to the instructions. The mapping, cache maintenance and conditional SVC checks also passed.

The in-desktop ArmTime checks returned identical operation counts. Times in centiseconds for the two runs of calls, word operations and SWIs were 34/34, 10/10 and 12/11 on the original and 35/62, 11/21 and 13/22 on CPU 04. The unusually slow second sample did not recur in a separate session. Seven CPU 04 checks before and after drawing took 32â€“34, 9â€“10 and 11â€“12 centiseconds respectively. These workloads stayed near their original speeds.

## Installation

For an existing v0.1.3 Windows x64 installation use the update archive. Shut down RISC OS and close Pi4Emu, extract the update separately and back up the old engine. Replace only `Pi4-Studio\qemu-system-aarch64.exe`. Launch `Pi4.exe` as usual. To roll back, close the emulator and restore the backup. Keep your existing SD image, ROM, HostFS files, DLLs and settings.

For a fresh installation extract the full archive to a new folder and follow `Pi4-portable.txt`. The factory SD overlay and the rest of the v0.1.3 setup are unchanged.

Source base [v0.1.3](https://github.com/riscosbits/Pi4Emu/tree/c89fd999bc98220a936205e6097ccd215a94df78). Apply `Fullscreen.patch` and `CPU04-Windows.patch` to that revision. Follow `riscos-pi4/windows-studio/BUILD-Studio.md`. The prior v0.1.3 patch is included for historical source compatibility. See `LICENCES.md` and the accompanying licence files.
