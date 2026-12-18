# Windows Pi 4 Studio

Studio provides a Windows x64 launcher and a local command-line and MCP client for the Pi 4 emulator. The original Windows and macOS launchers remain separate.

* [Build and test instructions](BUILD-Studio.md) cover QEMU, the launcher, the PiControl module, profiling and focused checks.
* [User guide](Studio-guide.md) covers booting, RAM, display, ROM import, SD backups and Control Bridge. Relative links to installed binaries apply to a packaged installation.
* [Windows launcher and bridge](studio/) build with .NET Framework 4.8. The ARM assembler source and verified module are included together.
* [Performance viewer](Pi4-Performance.html) reads a local DX11 log. The DMA fixture contains rectangle geometry for the supplied replay check.

Use trusted local ROMs and matched SD images. Personal ROMs, SD overlays, shared files, Windows dependencies and generated executables are excluded from this source directory. Keep them outside the checkout. Control Bridge is disabled by default. The private lab uses an explicit, separate CLI mode.
