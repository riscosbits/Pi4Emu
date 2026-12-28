# Pi4Emu 0.1.6 for Compute Module 5

Experimental ARM64 build for **64-bit Raspberry Pi OS Trixie** on a CM5. Physical CM5 testing is still needed.

**First boot → SDFS.** To boot from HostFS, [run SetupHost once from the SDFS desktop](#setting-up-hostfs-boot) before changing **Boot from**.

## Install

Use a desktop session. Keep at least 3 GB free for your guest. Open a terminal in the folder containing the package and its checksum file.

```sh
dpkg --print-architecture
sha256sum -c Pi4Emu-v0.1.6-CM5-arm64.deb.sha256
sudo apt install ./Pi4Emu-v0.1.6-CM5-arm64.deb
```

Check that the architecture reads `arm64` and the checksum passes before installing. APT can fetch the required libraries. This is a local unsigned package.

## Start

1. Open **Pi4Emu CM5** in the application menu or run `pi4emu-linux` as your normal user.
2. Select **Download and create desktop**. Pi4Emu fetches the 155 MiB ZIP from [RISC OS Open](https://www.riscosopen.org/content/downloads/raspberry-pi) and verifies the download and the finished card. The package includes RISC OS 5.31 and a clean writable SD layer. For offline setup choose the original `RISCOSPi.5.30.zip` or a matching clean 2 GiB `card.img`.
3. Leave **Boot from** set to **SDFS**. Start with 2 GB of guest RAM. Select **Save and start**. Use `pi4emu-linux --start` to reopen with saved settings.

To download and boot directly from a terminal, run `pi4emu-linux --download --start`. Existing desktops keep their files and skip the download.

Press **left Ctrl + left Alt + F** in the running display to enter or leave full screen. The **Menu** key opens the RISC OS menu at the pointer. Shut down RISC OS before closing its window.

This package uses the same instance layout as the other Linux builds. Back up an existing instance and its HostFS folder before upgrading. To keep a test instance separate, run `pi4emu-linux --instance "$HOME/Pi4Emu-CM5-test"`.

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

## Source

The CM5 kit includes `Pi4Emu-v0.1.6-Linux-Sources.tar.gz` and the native build scripts.


## Removable USB sticks

Insert a removable FAT32 USB stick. Up to four sticks can appear on the RISC OS icon bar. Click the drive to open it. Its menu shows access, capacity and free space. Linux can continue to see the stick. **Edits and deletions affect the real files immediately.** Avoid editing a file from both systems at once.

The default is read/write where the Linux mount permits it. Tick **Do not autoconnect USB drives** in Settings before starting to disable USB for this instance. The command-line equivalent is `--usb off`. USB is independent of the Control Bridge. Fixed drives, the system SD card and other filesystem formats are ignored.

Close files in both systems and choose **Dismount** in RISC OS. Wait for confirmation before unplugging. If Linux refuses, close the application using the stick and try again. If power-off is unavailable or the stick has multiple partitions, use the Linux desktop to finish ejection. The launcher never forces unmount. If Linux does not automount the drive, mount it in the desktop file manager. The portable build needs udev, udisksctl and notify-send on the host.

The supplied SDFS overlay and HostFS boot include Pi4USBTask. Existing SDFS users can copy `Pi4USB,ff8` from the application directory to the HostFS share as `Pi4USBTask,ff8`. In RISC OS copy Pi4USBTask to `!Boot.Choices.Boot.Tasks` on the SD drive, then restart. Reserve the name `Pi4USB` at the root of HostFS.

The guest uses direct HostFS file access. Linux reads Fat32FS creation timestamps where the filesystem reports them. When saving a RISC OS type that the filename does not imply, Linux may add a `,xxx` filetype suffix. Keep this suffix when copying files. The RISC OS Filer hides it.

### Windows Subsystem for Linux

Native Linux USB detection requires a Linux block device. For a Windows-owned stick, WSL2 also accepts an explicit `PI4_WSL_USB` environment variable naming an already mounted DrvFS drive root, for example `PI4_WSL_USB=/mnt/d pi4emu-linux --start`. The launcher checks the disk and volume through Windows PowerShell. Its read-only filetype helper obtains creation dates missing from DrvFS. This requires WSL interop and Windows on C:. Dismount releases the guest drive. Use Windows Eject before unplugging. Close the emulator before switching sticks on a shared drive letter.

## CPU06

The CM5 build includes CPU06, direct FAT32 USB access, manual or automatic DNS, guest refresh rate and centred 1:1 display. See the Linux README for settings.
