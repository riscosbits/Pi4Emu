# Pi4Emu boot files

## Setting up HostFS boot

**Start with SDFS. Run `SetupHost` once before choosing HostFS.** Downloading the SD image prepares the SDFS desktop. Selecting HostFS in the launcher does not copy that desktop. You can keep using SDFS and share files through HostFS without doing this setup.

1. Choose **Boot from → SDFS** with the supplied RISC OS 5.31 ROM. Start Pi4Emu.
2. Open **HostFS** on the RISC OS icon bar. For first-time setup, use an empty share. If it contains your files, keep them and use a fresh instance or a separate Windows extraction.
3. On the **RISC OS desktop**, press **F12**, type the following command and press **Return**. Use the RISC OS command line inside the emulator.

   ```text
   Run SDFS::0.$.!Boot.Resources.Pi4Boot.SetupHost
   ```

4. Wait for **Done**. Copying `!Boot` and the standard desktop folders can take several minutes. Press **Return**, shut down RISC OS and close the emulator window.
5. Reopen the launcher for the **same instance**. Select **Boot from → HostFS** and start it. On Linux and CM5, use **Save and start** even if the completion message mentions Pi4.exe.

**Check the result.** Press **F12**, enter `Show Boot$Dir` and press **Return**. A path starting with `HostFS:` confirms that the shared desktop is in use. Press **Return** to go back to the desktop.

**To switch back**, shut down and select **SDFS**. The two desktops do not synchronise. Keep the SD image because HostFS boot still uses it to start the drivers. Back up the HostFS folder separately from SD backups.

### If setup stops

- **HostFS already contains files.** If you previously completed setup in this instance, select HostFS and check `Boot$Dir`. If a copy was interrupted, preserve that folder and start with an empty share in a new instance.
- **SetupHost is missing.** Older writable SD layers can lack the setup files. Keep your existing desktop and create a fresh one using the current release. On Linux or CM5, run `pi4emu-linux --instance "$HOME/Pi4Emu-HostFS"` in a Linux terminal with an unused folder name. Use that same command each time you reopen this instance.
- **Looking for the files on the host?** The default Linux share is `~/.local/share/Pi4Emu/default/HostFS` unless you changed the data directory or instance. Windows uses `HostFS-531` in the extracted folder. The installed CM5 and Linux guide is `/usr/share/doc/pi4emu-linux-preview/README.md`.

## Maintainer notes

The remaining instructions are for preparing release images. Users of a packaged build can stop here.

The normal SD and the optional HostFS desktop use the same layout. Keep
HostFS, HostFSFiler, GVFill, HostNet and their backups together in
`!Boot.Resources.Pi4Boot`. The PreDesk file `ZPi4Host` loads them via
`<Boot$Dir>`. PiControl can still start in PreDesk as `ZPi4Ctl`. The
Windows launcher reuses an identical HostFS `ZPi4Ctl` for manual connections.
It only stages PiControl if needed, in the existing Pi4Boot directory or at
the root of a share without that directory.

## Prepare a clean SD template

Start from a disposable copy of the standard 0.1.4 overlay and an empty
HostFS share. Leave the published template unchanged. This procedure is
for the normal desktop, which has a PreDesk script. The offline debugger
lab has a separate boot sequence and pinned image digest.

1. Boot the copy and export the active files with these RISC OS commands.

   ```text
   Copy SDFS::0.$.!Boot.Choices.Boot.PreDesk.ZPi4Host HostFS:$.PreOld ~C~Q~D~P~V
   Copy SDFS::0.$.!Boot.Choices.Internet.Startup HostFS:$.NetOld ~C~Q~D~P~V
   ```

2. Run `python prepare.py PATH_TO_SHARE` on the host. It updates the
   module paths in both files, preserving other settings. A customised
   Internet startup can have no module paths at all.
3. Copy `Internal,feb` alongside NewPre and NewNet in the share. In RISC OS
   run `Run HostFS:$.Internal`. It changes the two loaders and moves the
   original module directory intact. If a command fails, discard the
   working copy and restart from the original.
4. Read back both files and the folder through HostFS. Verify the scripts
   match NewPre and NewNet byte for byte, and that the module hashes are
   unchanged. Check that `SDFS::0.$.Pi4Boot` is absent. Dismount the SD,
   stop the guest and test a fresh copy of the result.

## Optional HostFS desktop

Use the built-in 5.31 ROM and its two separate overlays in Pi4.exe.
Install GVFill 1.06 in both copies. Place `SetupHost,feb` and a copy of
`Pi4Start,feb` named `StartHost,feb` in the SDFS Pi4Boot directory.
In a second overlay save the
original SD `!Boot.!Run` as `!Boot.SDRun` and install `SDHostRun,feb` as
`!Boot.!Run` (Obey). Preserve the real !Run on the shared drive.
Use the same internal module layout in both !Boot directories. Put
`Pi4Start,feb` in `HostFS:$.!Boot.Resources.Pi4Boot` only. This leaves
both drive roots free of a separate Pi4Boot folder and Pi4Start file.

The SD starts the HostFS module so the shared drive can be read. If the
marker and shared !Run are present, Pi4Start selects HostFS and runs the
real !Boot. Otherwise the saved SD startup runs. Keep the SD's module
copies for recovery. Rename the marker to `Pi4Start-off,feb` with the
emulator closed to select the fallback. Restore its name to resume
HostFS boot.

Check `Show Boot$Dir`, `Show Choices$Write` and
`Show FileSwitch$CurrentFilingSystem`. All three must agree on HostFS
or SDFS. Check that the control bridge, HostFSFiler, GVFill and HostNet
are available after each boot.
