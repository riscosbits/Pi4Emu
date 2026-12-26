# Pi4Emu boot files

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

## Setting up HostFS boot

Start with a fresh extraction and select **SDFS** on the Machine page.
The first boot needs the matching base card. Leave the shared folder
empty for setup. At the RISC OS desktop press F12 and enter

```text
Run SDFS::0.$.!Boot.Resources.Pi4Boot.SetupHost
```

Wait for the completion message. The copy may take several minutes.
Press Return, shut down RISC OS, close the display and choose **HostFS**
in Pi4.exe. Save or start to remember the choice. Both profiles share
HostFS-531. Their SD overlays, backups and settings stay separate.

SetupHost copies the boot files and standard desktop folders once. It
stops if it finds a conflicting destination. Changes on the two drives
do not synchronise. Back up the shared folder separately. If setup is
interrupted, preserve the partial folder and retry with an empty share.
For the original desktop you can select SDFS at any time while stopped.
