# Pi 4 for Windows

Open [Pi4.exe](Pi4.exe). Shut down RISC OS in any earlier emulator using the same SD first. The existing [CPU launcher](Start-Pi4-CPU.cmd) remains available.

## Setting up HostFS boot

**Start with SDFS. Run `SetupHost` once before choosing HostFS.** Downloading the SD image prepares the SDFS desktop. Selecting HostFS in the launcher does not copy that desktop. You can keep using SDFS and share files through HostFS without doing this setup.

1. Choose **Boot from → SDFS** with the supplied RISC OS 5.31 ROM. Start Pi4Emu.
2. Open **HostFS** on the RISC OS icon bar. For first-time setup, use an empty share. If it contains your files, keep them and use a fresh instance or a separate Windows extraction.
3. On the **RISC OS desktop**, press **F12**, type the following command and press **Return**. Use the RISC OS command line inside the emulator.

   ```text
   Run SDFS::0.$.!Boot.Resources.Pi4Boot.SetupHost
   ```

4. Wait for **Done**. Copying `!Boot` and the standard desktop folders can take several minutes. Press **Return**, shut down RISC OS and close the emulator window.
5. Reopen the launcher for the **same instance**. Select **Boot from → HostFS** and start it. In Pi4.exe, the **Boot from** selector is on the **Machine** page.

**Check the result.** Press **F12**, enter `Show Boot$Dir` and press **Return**. A path starting with `HostFS:` confirms that the shared desktop is in use. Press **Return** to go back to the desktop.

**To switch back**, shut down and select **SDFS**. The two desktops do not synchronise. Keep the SD image because HostFS boot still uses it to start the drivers. Back up the HostFS folder separately from SD backups.

## First start

Open Pi4.exe and choose Boot from on the Machine page. SDFS uses the original SD desktop. HostFS runs !Boot from the shared folder using a separate startup SD. Both options use the built-in 5.31 ROM and share HostFS-531. Save or Start Pi 4 remembers the choice. Shut down RISC OS and close its display before switching drives.

Each boot drive keeps its own settings, writable SD and SD backups. For direct startup use Pi4.exe /start 531 for SDFS or Pi4.exe /start hostfs for HostFS. HostFS is available when State/Pi4-HostFS.qcow2 is installed.

1. On **Machine**, choose the ROM and RAM. The first launch selects the existing 5.31 development system, 4 GB and a 60 Hz guest refresh. The original 2 GB configuration is available. Older ROMs may need their original desktop files.
2. Leave **Native monitor size** on **RISC OS default** to keep the saved screen mode. If RISC OS uses Native, select **1920 × 1080** here to advertise a full HD monitor. **Automatic** colour order selects normal for the original 5.30 ROM and swaps red and blue for 5.31 and newer imports. If a new ROM swaps those colours, choose **Normal**.
3. Choose **Start Pi 4**. This saves the active setup in `State\Pi4.json` and its ROM-specific settings in `State\Profiles`. **Save** keeps the selected profile’s settings without starting. The base SD location is shared. Switching ROMs restores each ROM's saved memory, colour, sound, network and bridge options. Save before closing to keep changes. [Start-Pi4-Studio.cmd](Start-Pi4-Studio.cmd) starts with the saved settings.
4. Shut down RISC OS before closing the guest window. The launcher returns to the settings page. Closing the launcher while a guest runs minimises it so it can continue managing the session.

To start a particular ROM from Windows, select that profile, then choose **ROMs and storage → Save shortcut…**. This saves the profile and creates a new Windows shortcut. The shortcut follows later settings changes for that profile. It keeps working when you select a different ROM in the launcher. Use a new shortcut name. Moving the launcher can require a new shortcut.

From a command prompt, `Pi4.exe /start` starts the last saved profile. `Pi4.exe /start 531` selects the development profile. Imported ROMs use their 16-character directory names as IDs. A missing or unreadable profile opens the settings window with a warning so you can check the files. The launcher leaves the affected folders untouched.

RISC OS 5.31 uses the same writable SD and [HostFS-531](HostFS-531) as the existing CPU launcher. The original 5.30 profile uses its separate SD and [HostFS](HostFS). The launcher creates the default HostFS-531 folder on first start or when you choose **Open HostFS**. HostFS gives the guest write access to the files in that folder. HostNet uses Windows sockets. The HostNet switch controls the host socket service, so a loaded guest module can still be present when sockets are off. The normal desktop boot synchronises the guest clock with Windows.

HostNet supplies socket access through Windows. Do not expect a DHCP lease on a virtual USB adaptor. LAN broadcast discovery for Access and ShareFS is still unverified. A working browser alone does not establish that those protocols work.

## Networking and DNS

Windows can keep DHCP and IPv6 enabled. HostNet uses IPv4. On **Machine**, select the ROM, tick **HostNet sockets** and choose **Start Pi 4**. Try opening http://example.com/ in NetSurf.

- **Automatic (Windows)** looks up the first IPv4 DNS server on the active default route at each launch. Without an IPv4 server it falls back to the SD setting.
- **Manual IPv4** accepts a DNS server address. Find one with `ipconfig /all` in Windows under **DNS Servers** on the active adapter.
- **Use SD card** leaves DNS entirely to RISC OS.

The launcher forwards only DNS requests to the supplied SD's default resolver, 192.168.1.254, on port 53. It leaves custom RISC OS resolver addresses alone. The command `Show Inet$Resolvers` displays the guest setting even while forwarding is active. Reopen Pi4Emu after changing networks.

On the supplied card the file `SDFS::0.$.!Boot.Choices.Internet.Startup` sets the default. To override it inside RISC OS, back up the stopped card, then add a final line such as `Set Inet$Resolvers 192.168.1.1` to `SDFS::0.$.!Boot.Choices.Internet.User`. Use your own IPv4 DNS server. Restart to apply it. Remove that line to undo. Keep the original Startup intact because it loads HostFS and HostNet too.

At F12, `HostNetInfo` should report a live doorbell. `Help Internet` shows HostNet 6.01 on the supplied image. These check the module and emulator link. Use NetSurf to confirm access to a website.

## Screen and input

Press **Ctrl+Alt+F** or **Alt+Enter** in the emulator window to switch to full screen. You can also right-click its title bar and choose **Full screen**. Move the pointer to the top centre of the screen and click **Exit full screen**, or press either shortcut again to return to the previous window. Full screen scales the desktop to fit the monitor and keeps pixels square.

With the emulator window focused, point at an icon or window and press the keyboard Menu key (also called Application) to open its RISC OS menu. It works like the middle mouse button.

**Configure → Screen → Set** in RISC OS saves a particular resolution on the SD. It takes priority over the monitor preference. **Try** previews it. Display Manager changes the current session. Use **Native → Set** to follow the Windows launcher's monitor preference. The earlier Screen plugin issue on the original 5.30 image may still occur.

When the desktop fits, one guest pixel occupies one host pixel. If the window is smaller, the whole desktop scales proportionally with borders. The title shows actual Windows redraws per second. Unchanged frames can be skipped. The guest's 60 Hz setting does not guarantee 60 redraws per second. Use the 30 Hz option for compatibility.

The **Advanced** page includes the previous PC-relative ARM translation mode and a full framebuffer copy option for diagnosing display problems. Leave both unchecked for normal use. On plain Windows RAM, the 32-bit display can use [Windows write tracking](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-getwritewatch) to find small changes. Large redraws temporarily return to full comparisons. The display log shows tracked polls and how often the screen was clean. Temporary file RAM uses the ordinary comparison path.

## Protect the SD

In **ROMs and storage**, select **Back up SD** while stopped. This backs up the writable overlay and its checksum in `State\Backups`. Keep the matching `.sha256` file. **Restore SD** verifies the selected profile's backup and makes a safety copy of the current overlay before replacing it. A backup of the overlay still needs the original base `card.img`. Save the HostFS directory separately.

To relocate the original 2 GB image, copy it intact and choose **Advanced → Locate card.img…**. The launcher checks its SHA-256 digest before using it read-only. The setting applies to all Studio profiles. **Use original** returns to the original Desktop location. The previous launchers still expect the original path.

Checking a relocated base for the first time may take half a minute. On a fixed NTFS drive, the launcher remembers a successful check using the file identity, size and Windows change times in `State\Pi4-base.check`. It verifies a changed file again. Other drive types can require a fresh check at every launch.

## Import an update

1. Download a trusted Raspberry Pi ROM, for example from the [RISC OS Open Raspberry Pi downloads](https://www.riscosopen.org/content/downloads/raspberry-pi). Keep the supplier's licence and accompanying files.
2. Open **ROMs and storage → Import ROM…**. Select the Pi image, or a ZIP containing one `RISCOS.IMG`. Give it a distinct name. You can copy the selected profile's stopped SD or start with the supplied clean overlay. The Studio clean overlay includes a PreDesk script for host services and the PiControl module. It needs the same base image as the built-in profiles.
3. Leave CMOS blank for automatic setup. A compressed ROM runs briefly in an emulator with no SD, HostFS, HostNet sockets or bridge. The importer locates EtherGENET in that ROM's module list and prepares matching CMOS. If a specialist supplier provides a matching 2,052-byte `cmos.bin`, select it explicitly.
4. Choose **Import**, then **Save** or **Start Pi 4**. Each imported ROM has a separate directory under `Pi4-ROMs`, its own writable SD copy and a new empty HostFS directory. The previous profile stays available in the ROM list. Replacing a file directly can break its CMOS pairing, so import updates through the launcher.

Only mark a ROM as **specialist** if it supports 8 GB. This enables the experimental 8 GB option for that profile. Stock profiles offer 2 GB and 4 GB. On 5.31 the 4 GB machine reports 3,963 MiB of DRAM after reservations. Run `Pi4Memory` through the bridge to see how much your ROM recognises.

Ordinary RAM needs Windows commit space for the guest plus at least 512 MiB for overhead. When Windows is short of memory, the launcher offers available alternatives for that session. Choose less RAM or **Use temporary RAM**. The launcher remembers the original settings for next time. To make a permanent change, select the smaller size on **Machine** or use **Advanced → Back RAM with a temporary file** and save.

For temporary RAM allow 1 GB of free commit space and the guest RAM size plus 2 GB free on your local Windows TEMP drive. It must support sparse files, for example NTFS. Keep this space available throughout the session. A 4 GB temporary guest took about a minute to boot on the development PC. The initial low-resolution screen can last for a while. Heavy paging can slow down the guest. Guest memory can reach disk, so leave this option off for sensitive workloads. The file is deleted on exit. It does not save a session or change the Windows page file.

## Control Bridge

This is optional and off initially. Turn on **Enable Control Bridge** on **Machine** before starting. Local applications running with your Windows account can then inspect the emulated screen and RAM, send input, use that profile's HostFS and issue guest commands. Use it only with trusted programs and ROMs. It uses an account-restricted Windows named pipe and private QEMU standard streams. There is no TCP control listener.

1. Wait for the RISC OS desktop. Leave the guest keyboard free, then select **Control Bridge → Connect**. If offline, Connect sends F12 and loads the matching HostFS copy of `!Boot.Choices.Boot.PreDesk.ZPi4Ctl`. If that copy is missing or different, the launcher supplies PiControl inside `!Boot.Resources.Pi4Boot` or, on shares without that directory, at the HostFS root. Enabling the bridge alone creates no module file. Existing copies are left in place.
2. Run `Pi4Memory`, `Time`, `HostNetInfo` or another non-interactive command in the command box. Up and Down recall previous commands. The bridge captures text, exit status and RISC OS errors. The command line shares the guest's current directory and system variables.
3. **Load at startup…** optionally copies the module to `!Boot.Choices.Boot.PreDesk.ZPi4Ctl` on the selected boot drive. It stays dormant when the bridge is disabled. To uninstall automatic loading, remove only that PreDesk file after verifying it is your PiControl module. Closing the emulator ends the control connection.

Avoid interactive CLI programs, commands that wait for a key and commands that replace the current application. Use the keyboard tools for interactive applications. Guest commands accept one printable ASCII line up to 1,023 characters. Output is capped at 256 KiB. A timeout does not forcibly abort an executing guest command. Choose **Late result** or run `Pi4Control result` to collect a completed reply before repeating a command.

### Command prompt

Run these examples from the folder containing the launcher. The PNG filename must be new.

```bat
Pi4Control status
Pi4Control connect
Pi4Control run "Pi4Memory"
Pi4Control run "Cat HostFS:$"
Pi4Control screenshot screen.png
Pi4Control list
Pi4Control regs
Pi4Control help
```

HostFS paths are relative to the active share and use `/`. The write tool accepts Latin-1 text and appends the supplied RISC OS filetype, default `,fff`. The CLI reads UTF-8 from standard input. Reading by leafname alone is supported when a unique filetype matches. HostFS writes can replace existing files. Mouse positions use guest pixels measured from the upper left of the screenshot. Keyboard mapping assumes a UK layout.

For a binary module, use `Pi4Control put MyModule Programs/MyModule ffa`. The last argument is the optional RISC OS filetype. Without it the target name is used as given. `Pi4Control get Programs/MyModule MyCopy.bin` saves an exact copy to a new Windows file. Both commands support up to 1 MiB per file. The two MCP file tools accept `base64=true` for binary transfers. Put and write can replace existing HostFS files.

The launcher’s left panel displays the actual guest resolution and bridge state while the launcher has focus. **Bridge ready** means you can issue commands straight away. With host sockets turned off, an existing network startup script may interrupt automatic module loading. In that case wait for the desktop and choose **Connect**.

### Codex or another MCP client

The ordinary command-line client works without an MCP setup. **Copy MCP settings** copies a TOML entry with the correct absolute path. It does not edit any settings. Add the entry once to the intended [Codex MCP configuration](https://developers.openai.com/codex/mcp) if desired. Other clients can launch `Pi4Control.exe` with the single argument `mcp` over standard input and output. Keep the Pi and RPCEmu server names distinct. Both expose tools named `riscos_run`, so check `pi4_status` before sending input or writing a file.

| Purpose | Tools |
| --- | --- |
| Session | `pi4_status`, `pi4_connect`, `pi4_result` |
| Guest CLI and files | `riscos_run`, `riscos_list`, `riscos_read_file`, `riscos_write_file` |
| Display and input | `riscos_screenshot`, `riscos_mouse_move`, `riscos_click`, `riscos_drag`, `riscos_scroll`, `riscos_send_key`, `riscos_send_text` |
| CPU | `riscos_debug_status`, `riscos_debug_registers`, `riscos_debug_pause`, `riscos_debug_resume`, `riscos_debug_read_memory`, `riscos_debug_disassemble` |
| Execution | `riscos_debug_step`, `riscos_debug_step_over`, `riscos_debug_run_to`, `riscos_debug_breakpoint` |
| Call stack and names | `riscos_debug_backtrace`, `riscos_debug_step_out`, `riscos_debug_symbols` |

Choose **This desktop** under **Copy MCP settings…** to work with the visible desktop, or **Private lab** for an independent test machine. The normal server connects to a running launcher, so it cannot start the saved machine remotely. If several servers are available, check `pi4_status` for `session` before using a tool.

### Private lab

Use this mode to work directly with a clean copy of stock RISC OS 5.31. No visible emulator or Control Bridge setting is required. The lab disables sound and host sockets, uses a fresh copy of its own SD and shares a new, empty HostFS directory apart from the control module. The Windows user and the base image are the same as for the normal launcher. Only run trusted software.

```bat
Pi4Control lab run "Time" "Pi4Memory"
Pi4Control lab 4 run "Pi4Memory" "Cat HostFS:$"
```

Commands run in order on one boot and stop at the first reported error. Each invocation starts afresh, using 2 GB by default or 4 GB on request. A lab can run alongside your desktop if Windows has sufficient free memory.

With `Pi4Control lab mcp`, the client connects over standard input and output. Call `pi4_connect` to boot the lab. Allow up to 100 seconds for the guest module after the emulator starts. Use `pi4_status` for the current screen, RAM and HostFS path. The module can become ready before the desktop finishes drawing. Use `pi4_lab_stop` to discard this session and `pi4_connect` to start a new one. Closing the client also stops the guest. Use a tool timeout of 180 seconds. To select 4 GB, use `args = ["lab", "4", "mcp"]` in the copied settings.

The lab discards SD writes at normal exit. Save results on HostFS before closing. Generated files stay in the session directory under `State\Labs`. An interrupted process may leave its temporary files there. The lab has no connection to the desktop's control pipe.

### ARM debugging

Control Bridge must be enabled. CPU tools work from power-on, before the guest command module loads. These tools pause the whole Pi and inspect its first ARM core. On **Control Bridge** choose **Pause**, **Step** or **Registers**, then **Resume** to return to the desktop. A session paused in the debugger looks frozen until you resume it. The equivalent command line sequence is below.

```bat
Pi4Control pause
Pi4Control regs
Pi4Control step 1
Pi4Control debug
Pi4Control resume
```

Supply addresses in hex. For example, `Pi4Control disasm FC000000 8` requests eight instructions at the RISC OS ROM base. The memory tools reject addresses outside guest RAM. Use `physical` through MCP to inspect guest physical addresses. For a running guest, these reads pause it briefly and resume it. An already paused guest stays paused.

While paused, use `Pi4Control break add FC000000`, substituting your target address, then `Pi4Control resume`. Use `break list`, `break disable FC000000`, `break enable FC000000`, `break del FC000000` or `break clear` to manage up to 64 simple virtual PC breakpoints. They last for this emulator session. They can slow down translation. Other guest tasks can use the same virtual address.

`step` accepts 1 to 64 instructions. `over` steps over an ARM BL or BLX by running to the following instruction. Use `step` in Thumb code. `until FC000000` runs to a one-shot PC. Substitute the desired address. A call may never return, so check `debug` and use `pause` to cancel an outstanding target. A wait-for-interrupt instruction can stall a step. The bridge stops the machine if stepping times out.

`Pi4Control stack 8` follows up to eight APCS frames. A result marked `truncated` is incomplete. Handwritten assembly, leaf functions and optimised code can omit or reuse R11, so frames can be missing even in an apparently complete walk. From pause, `Pi4Control out` uses the likely return address saved in the frame or in R14. It reports which source was used. Check the stopping PC.

For symbolic addresses, put a plain text map in HostFS, one hexadecimal address and name per line. For example, use `FC000000 ROMStart` and `FC010000 ImageHeader` on separate lines. Names and addresses must be unique. Blank lines and lines starting with # or a semicolon are ignored. A label extends up to the next label. The last one matches only its own address.

```bat
Pi4Control symbols load MyMap
Pi4Control symbols find ROMStart
Pi4Control symbols lookup FC000004
Pi4Control disasm @ROMStart 4
Pi4Control symbols clear
```

Use `@name` for a breakpoint, run-to target, memory read or disassembly. Maps last for the current session. Supply the path relative to HostFS.

The Pi command transport is a small ARM module using the Pi host-service device. The RPCEmu server can stay installed separately. The Pi bridge currently excludes clipboard sharing, whole-machine snapshots, reset, conditional breakpoints, event tracing and watchpoints. Use SD backups for persistent files. A restricted execution token can be refused by the Windows pipe even when the regular desktop client works.

The startup log is `State\Pi4-last.log`. The Direct3D log is `Pi4-Studio\dx11-debug.txt`. Both are available from **Advanced**.

## Check your display speed

1. Drag a window for about five seconds, then scroll through a directory.
2. Open the [performance viewer](Pi4-Performance.html) and choose the `dx11-debug.txt` file from the `Pi4-Studio` folder. The viewer reads the file locally. There is no need to enable the bridge.
3. Choose the session and guest resolution. The chart shows Windows redraws and guest screen uploads during mouse activity. The numbers above it cover all matching samples. Reopen the log to refresh it.

Larger and smaller windows fit the whole desktop with square pixels and borders where needed. Right-click the title bar and enable **Centre at 1:1 in larger windows** to keep native pixels with borders after enlarging the window. Clear it to resume upscaling. **Native size (1:1)** resizes the window to the guest size when it fits. Full screen always fits the monitor. Older logs have no timed motion samples. The viewer can show their counters but cannot calculate a redraw rate from them.

## What changed in this build

On 18 December 2026 I compared this Windows build with the previous Pi4-CPU executable. BBC BASIC summed 1 to 850,000 four times with 32-bit integer variables. Each pass returned 473172136. The timings cover the loop between the same two HostFS markers, excluding startup. The screen size was checked before and after the 1080p run.

| RISC OS mode | Previous elapsed | Studio elapsed | Time saved |
| --- | --- | --- | --- |
| 1920 × 1080 | 3.012 s | 2.676 s | 11% |
| 1440 × 900 | 4.277 s | 2.909 s | 32% |

These are single paired runs on the development PC, with a private 2 GB guest and no Windows display. Each row compares two executables at the same resolution. The 1080p run switched BASIC to that mode before measurement. The 1440 × 900 run used the restored desktop. Background activity varies. Use the figures to compare builds within a row.

In a separate five-second 1080p NetSurf window drag, the guest reported 144 pointer positions, up from 100 on the earlier setup. The builds used their respective 60 Hz and 30 Hz settings. This counts guest pointer updates, independent of the Windows presentation rate. A human comparison of the new Direct3D window remains outstanding.

The stock 4 GB desktop returned 3,963 MiB of DRAM. An independent board check verified distinct RAM below and above 4 GB and at the final word of the 8 GB board. Guest recognition of the full 8 GB still needs a suitable ROM.

## Development files

[Source kit and build instructions](Pi4-Studio-source.zip) · [Cumulative QEMU patch](Pi4-Studio.patch) · [SHA-256 checksums](Pi4-Studio-SHA256.txt)
