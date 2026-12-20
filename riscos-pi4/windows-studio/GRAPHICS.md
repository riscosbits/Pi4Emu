# Windows desktop graphics

The 32-bit Direct3D display can reuse the previous frame for window moves and scrolling. Guest RAM remains authoritative. RISC OS sees the result of every DMA transfer immediately, including transfers that overlap.

The DMA device publishes the geometry of a completed RAM copy of at least 128 KiB. The display thread checks the addresses against the current visible surface and clips the copy to the changed area. It compares the proposed source pixels in its previous frame with the current destination. If any differ, the ordinary upload handles the change. A dropped frame invalidates the CPU shadow so the following frame refreshes the texture.

On a match, Direct3D copies the pixels through an intermediate texture so overlapping rectangles work in both directions. The CPU mirrors that move in its shadow and uploads the remaining strips. Texture allocation is optional and limited to one extra surface per display mode. It uses about 8 MiB at 1920 × 1080 and 32 MiB at 3840 × 2160.

The fitted display generates only the mip levels needed at its current size. Native display still uses a one-to-one texel lookup. Plain contiguous fills and already mapped sprite rows also take shorter paths in the host blitter. Sprite masks, alpha compositing and font rasterisation keep their existing RISC OS semantics.

## Check a session

Use a 32-bit desktop with normal display updates enabled. Scroll a large Filer window, drag it across another window, then resize the emulator. Check the periodic frame lines in Pi4-Studio/dx11-debug.txt. The GPU moves counter records accepted copies. The two sizes count texture data reused and uploaded since startup. Direct ARM drawing, tiny transfers and a repaint over a proposed copy can all result in ordinary uploads. Full-copy mode bypasses this optimisation.

## Graphics update 02

GVFill 1.04 sends eligible 32-bit sprite plots to the Windows CPU. The
host blitter can combine a one-bit mask or eight-bit alpha plane with
constant translucency. Plotting without the mask flag ignores the mask.
This works at the guest's chosen resolution. Transformed sprites,
colour conversion, off-screen output and non-store raster operations
stay with SpriteExtend. The Direct3D presentation settings are unchanged.

FontManager still paints the glyphs. Two experiments with the ARM
translator preserved the pixels but increased median CPU time on an
isolated Homerton.Medium test. The release retains the original ARM
translator. It needs no ROM changes or font substitutions.

### Reproducing the comparison

Use a disposable desktop at 1920 by 1080, 32-bit colour, with a clear
desktop and the pointer outside the test area. The commands draw directly
on the display. In the blitter directory build the test module with
`python paint-probe.py --llvm <LLVM-bin-directory> PaintProbe,ffa`.
Copy it into HostFS and run the following commands through PiControl.

```text
RMLoad HostFS:$.PaintProbe
SprStats
PaintCheck
SprStats
PaintTime
```

PaintCheck prints four timing fields, followed by four hexadecimal
checksums covering text, the main sprite strip, a clipped mask and ARM
shifts. Compare against the same desktop with the previous executable
and GVFill 1.03. The desktop background affects these checksums.
The 13 foreground plots include odd widths, ignored masks, opacity
boundaries, combined opacity and left clipping. With 1.04, all 26
plots including backgrounds should count as accepted on a supported host.

PaintTime prints four hexadecimal times in centiseconds. In order they
cover 400 binary masks, 400 alpha masks, 400 half-opacity plots and
1,500 Homerton.Medium string paints. These numbers measure guest drawing
work. They do not measure presentation rate or complete desktop latency.
