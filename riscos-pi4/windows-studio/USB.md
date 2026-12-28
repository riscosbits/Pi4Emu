# FAT32 USB drives on Windows

1. Plug in a removable FAT32 USB stick. Up to four sticks can be connected before or after RISC OS starts.
2. Open the drive from its named RISC OS icon. Windows keeps the stick mounted. The icon menu shows access, capacity and free space.
3. Close files on the stick in RISC OS and Windows. Choose **Dismount** from the drive's RISC OS menu. **Wait for the safe-to-unplug notification** or check the status under **Advanced** before unplugging.

**Drives are read/write by default.** Changes and deletions affect the real stick immediately. Avoid editing the same file simultaneously from Windows and RISC OS. Write-protected media remain protected. Only connect media you trust with the guest.

To disable USB for a boot profile, tick **Advanced > Do not autoconnect USB drives** before starting the emulator. Old per-stick permissions and working-copy options are ignored. Previous working images in `State/USB` are left intact. This version never imports them or writes them back.

## Safe removal

Pi4Emu flushes guest file writes when files close. Dismount requests safe hardware removal from Windows. A guest file left open can prevent dismount. If Windows refuses, leave the stick connected, close any programs using it and try again from the restored drive icon. For a disk with multiple partitions or a system that refuses hardware removal, close guest files and use Windows Eject. Closing Pi4Emu alone does not eject the hardware.

## If a drive is missing

- Windows must recognise a removable USB disk, mount the FAT32 volume and assign a letter. Other formats and fixed drives are ignored, as are drives holding Windows, the emulator or the base SD card.
- Reserve `Pi4USB` at the root of HostFS for the virtual drive list. Reopen files from the icon after reconnecting because the RISC OS path changes.
- HostFS boot installs `Pi4USBTask` in `!Boot.Choices.Boot.Tasks`. The supplied 5.31 SDFS overlay also includes the task. For an older personal SDFS overlay, copy `Pi4USBTask` from `HostFS:$.!Boot.Choices.Boot.Tasks` (or the root of HostFS if there is no Tasks folder) into the SD's `!Boot.Choices.Boot.Tasks` and restart.
- A creation date of 1 January 2107 can carry RISC OS filetype information. Changing that date in Windows can erase the filetype.

## Rebuilding

The source includes `studio/Pi4USB,ff8`. To regenerate it after editing `studio/Pi4USB.c`, run `sh studio/build-pi4usb.sh` from `riscos-pi4/windows-studio` with GNU Arm Embedded GCC and binutils on the path. Follow `BUILD-Studio.md` for the Windows engine and launcher. The launcher embeds the guest task.
