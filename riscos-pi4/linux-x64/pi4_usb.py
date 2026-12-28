# SPDX-License-Identifier: GPL-2.0-or-later
"""Direct FAT32 sticks for native Linux. Never read or write raw media."""
from dataclasses import dataclass
import json
import os
from pathlib import Path
import re
import secrets
import select
import shutil
import socket
import subprocess
import sys
import time

CHANNEL = '/machine/soc/peripherals/vmchannel'
TASK = 'Pi4USBTask,ff8'


def prepare(share, hostboot):
    index = share/'Pi4USB'
    if index.exists() or index.is_symlink():
        raise ValueError('Rename the existing Pi4USB item in HostFS or turn off USB autoconnect.')
    folder = share
    for name in ('!Boot', 'Choices', 'Boot', 'Tasks'):
        folder /= name
        if folder.is_symlink():
            raise ValueError('Cannot install the USB task through a link.')
        if not folder.is_dir() and not hostboot:
            # Keep the first-run share empty so SetupHost can populate it.
            return
        folder.mkdir(mode=0o700, exist_ok=True)
    dest = folder/TASK
    data = Path(__file__).with_name('Pi4USB,ff8').read_bytes()
    if dest.is_symlink():
        raise ValueError('USB task cannot be a symbolic link.')
    if dest.exists():
        if not dest.is_file() or dest.stat().st_size != len(data) or dest.read_bytes() != data:
            raise ValueError('Existing Pi4USBTask differs. It has been left unchanged.')
    else:
        with dest.open('xb') as f:
            f.write(data)


def notify(message):
    print('Pi4Emu USB:', message, file=sys.stderr, flush=True)
    if shutil.which('notify-send') and os.environ.get('DBUS_SESSION_BUS_ADDRESS'):
        try:
            subprocess.run(['notify-send', 'Pi4Emu USB', message], timeout=4,
                           stdin=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        except (OSError, subprocess.TimeoutExpired):
            pass


def udisks(action, node):
    try:
        subprocess.run(['udisksctl', action, '--block-device', node,
                        '--no-user-interaction'], capture_output=True,
                       stdin=subprocess.DEVNULL, timeout=40, check=True)
    except (OSError, subprocess.SubprocessError) as exc:
        raise OSError(f'Linux could not {action} {node}.') from exc


def mounts():
    """Index only whole filesystem mounts. Never follow a bind of a subfolder."""
    result = {}
    for line in Path('/proc/self/mountinfo').read_bytes().splitlines():
        left, right = line.split(b' - ', 1)
        fields = left.split()
        if right.split()[0] != b'vfat' or fields[3] != b'/':
            continue
        path = os.fsdecode(re.sub(rb'\\([0-7]{3})', lambda m: bytes([int(m[1], 8)]), fields[4]))
        if '|' in path or not os.path.isabs(path) or os.path.realpath(path) != path:
            continue
        result.setdefault(fields[2].decode(), []).append(
            (path, int(fields[0]), b'ro' in fields[5].split(b',')))
    return result


@dataclass(frozen=True)
class Stick:
    node: str
    disk: str
    seq: str
    dev: str
    label: str
    protected: bool
    single: bool

    def current(self):
        if not self.disk:
            drive = wsl_drive()
            return bool(drive and drive[0]+':' == self.node and drive[1] == self.dev
                        and str(drive[2][1]) == self.seq)
        try:
            block = Path('/sys/class/block')
            disk = block/Path(self.disk).name
            part = block/Path(self.node).name
            stat = os.stat(self.node)
            return (disk.joinpath('diskseq').read_text().strip() == self.seq and
                    part.resolve().is_relative_to(disk.resolve()) and
                    part.joinpath('dev').read_text().strip() == self.dev and
                    f'{os.major(stat.st_rdev)}:{os.minor(stat.st_rdev)}' == self.dev)
        except OSError:
            return False



# WSL does not expose removable media as Linux USB devices. An explicit
# PI4_WSL_USB path may name one already mounted drive-letter root. Only a
# Windows-confirmed removable FAT32 USB disk can grant this exception.
def wsl_drive():
    path = os.environ.get('PI4_WSL_USB')
    if not path or not os.environ.get('WSL_INTEROP'):
        return None
    for line in Path('/proc/self/mountinfo').read_text(errors='replace').splitlines():
        left, right = line.split(' - ', 1)
        fields = left.split()
        fs, source, options = right.split()[:3]
        mount = re.sub(r'\\([0-7]{3})', lambda m:chr(int(m[1], 8)), fields[4])
        if (mount == path and os.path.realpath(path) == path and fields[3] == '/' and
                fs == '9p' and 'aname=drvfs;' in options and
                re.fullmatch(r'[A-Za-z]:(?:\\134)?', source)):
            return source[0].upper(), fields[2], (path, int(fields[0]), 'ro' in fields[5].split(','))
    return None


def windows_volume(letter):
    if not re.fullmatch('[A-Z]',letter):
        raise ValueError('Expected a drive letter')
    ps = r"""
$ErrorActionPreference='Stop'
$vol=[IO.DriveInfo]::new('LETTER:\')
if ($vol.DriveType -ne 'Removable' -or $vol.DriveFormat -ne 'FAT32') {exit 2}
$part=Get-Partition -DriveLetter LETTER
$disk=Get-Disk -Number $part.DiskNumber
if ($disk.BusType -ne 'USB' -or $disk.IsSystem -or $disk.IsBoot) {exit 3}
$info=Get-Volume -DriveLetter LETTER
@{id=$info.UniqueId;label=($vol.VolumeLabel -replace '[^a-zA-Z0-9-]','');ro=[bool]$disk.IsReadOnly;size=$vol.TotalSize}|ConvertTo-Json -Compress
"""
    cmd = ['/mnt/c/Windows/System32/WindowsPowerShell/v1.0/powershell.exe',
           '-NoProfile','-NonInteractive','-Command',ps.replace('LETTER',letter)]
    return json.loads(subprocess.check_output(cmd,timeout=20,stdin=subprocess.DEVNULL))


# DrvFS omits Windows creation time from statx. This read-only helper receives
# only base64 UTF-8 relative names over a private inherited socket, never code.
PS='/mnt/c/Windows/System32/WindowsPowerShell/v1.0/powershell.exe'
SCRIPT=r"""
$ErrorActionPreference='Stop'
$root='LETTER:\'
[Console]::WriteLine('READY')
while ($null -ne ($line=[Console]::ReadLine())) {
  $answer='---'
  try {
    $relative=[Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($line))
    $path=[IO.Path]::GetFullPath($root+$relative)
    if ($path.StartsWith($root) -and -not $relative.Contains(':')) {
      $t=[IO.File]::GetCreationTime($path)
      if ($t.Year -eq 2107 -and $t.DayOfYear -eq 1 -and $t.Hour -lt 16 -and $t.Minute -lt 16 -and $t.Second -lt 32) {
        $answer=('{0:x3}' -f ($t.Hour*256+$t.Minute*16+($t.Second -shr 1)))
      }
    }
  } catch {}
  [Console]::WriteLine($answer)
}
"""
def windows_metadata(letter):
    if len(letter)!=1 or letter not in 'ABCDEFGHIJKLMNOPQRSTUVWXYZ':
        raise ValueError('Invalid drive')
    sock, child = socket.socketpair()
    sock.settimeout(10)
    p=subprocess.Popen([PS,'-NoProfile','-NonInteractive','-Command',SCRIPT.replace('LETTER',letter)],
                       stdin=child,stdout=child)
    child.close()
    with sock.makefile('rb', buffering=0) as startup:
        if startup.readline(32).strip() != b'READY':
            sock.close()
            raise ValueError('Windows metadata reader did not start')
    sock.settimeout(None)
    return sock, p


def setup_windows():
    drive = wsl_drive()
    if not drive:
        return None
    letter, dev, mount = drive
    info = windows_volume(letter)
    sv = os.statvfs(mount[0])
    if not info['id'] or info['size'] != sv.f_blocks*sv.f_frsize or drive != wsl_drive():
        raise ValueError('The WSL USB volume changed.')
    return Stick(letter+':', '', str(mount[1]), dev,
                 info['label'][:11] or 'USB'+letter, info['ro'], False)



def physical():
    """Read udev's existing probe results, never guess FAT32 from 'vfat' alone."""
    block = Path('/sys/class/block')
    nodes = list(block.iterdir())
    for disk in nodes:
        if not re.fullmatch(r'sd[a-z]+', disk.name):
            continue
        try:
            chain = disk.resolve(strict=True).parents
            controller = next((p for p in chain if (p/'idVendor').is_file()
                               and (p/'idProduct').is_file()), None)
            if controller is None or not any(re.fullmatch(r'usb\d+', p.name) for p in chain):
                continue
            if (disk/'removable').read_text().strip() != '1':
                continue
            seq = (disk/'diskseq').read_text().strip()
            parts = [p for p in nodes if p.resolve().parent == disk.resolve()]
            single = len(parts) <= 1 and not any(
                q != disk and re.fullmatch(r'sd[a-z]+', q.name) and
                q.resolve().is_relative_to(controller) for q in nodes)
            for node in parts or [disk]:
                dev = (node/'dev').read_text().strip()
                db = Path('/run/udev/data')/('b'+dev)
                if not db.is_file():
                    continue
                props = dict(line[2:].split('=', 1) for line in
                             db.read_text(errors='replace').splitlines()
                             if line.startswith('E:') and '=' in line)
                if (props.get('ID_FS_TYPE') != 'vfat' or props.get('ID_FS_VERSION') != 'FAT32'
                        or props.get('ID_FS_USAGE') != 'filesystem'
                        or props.get('UDISKS_IGNORE') == '1' or props.get('UDISKS_SYSTEM') == '1'):
                    continue
                label = re.sub('[^A-Za-z0-9-]', '', props.get('ID_FS_LABEL', '')).strip('-')[:11]
                item = Stick('/dev/'+node.name, '/dev/'+disk.name, seq, dev,
                             label or 'USB'+node.name[2:].upper(),
                             (node/'ro').read_text().strip() == '1', single)
                if item.current():
                    yield item
        except OSError:
            continue  # insertion/removal while walking sysfs


def eligible(stick, roots):
    drive = None if stick.disk else wsl_drive()
    choices = [drive[2]] if drive else mounts().get(stick.dev, [])
    if len(choices) != 1 or not stick.current():
        return None
    path, ident, readonly = choices[0]
    if not os.access(path, os.R_OK | os.X_OK) or any(root.is_relative_to(path) for root in roots):
        return None
    return path, ident, readonly or stick.protected or not os.access(path, os.W_OK)


class Watcher:
    def __init__(self, command, roots, windows=None):
        self.command, self.roots = command, roots
        self.slots = {}
        self.seen = set()
        self.held = set()
        self.windows = windows

    def bind(self, slot, *args):
        self.command('qom-set', path=CHANNEL, property='pi-usb',
                     value='|'.join(map(str, (slot, *args))))

    def scan(self):
        disks = set(physical())
        if self.windows and self.windows.current():
            disks.add(self.windows)
        self.seen.intersection_update(disks)
        self.held.intersection_update(disks)
        for i, (v, mount) in list(self.slots.items()):
            if v not in disks or eligible(v, self.roots) != mount:
                self.bind(i)
                del self.slots[i]
        for v in sorted(disks, key=lambda s:s.node):
            if len(self.slots) == 4:
                break
            if v in self.held or any(x[0] == v for x in self.slots.values()):
                continue
            mount = eligible(v, self.roots)
            if v not in self.seen:
                self.seen.add(v)
                if not mount and v.disk and v.dev not in mounts() and v.current():
                    try:
                        udisks('mount', v.node)
                    except OSError:
                        pass  # desktop automounter may already be mounting it
                    mount = eligible(v, self.roots)
            if not mount:
                continue
            i = next(j for j in range(4) if j not in self.slots)
            path, ident, ro = mount
            self.bind(i, path, v.dev if v.disk else 'W'+v.dev, ident, v.label+'-'+secrets.token_hex(4), 'ro' if ro else 'rw')
            self.slots[i] = v, mount
            notify(v.label + (' connected read-only.' if ro else ' connected read/write.'))

    def ejects(self):
        if not self.slots:
            return
        status = self.command('qom-get', path=CHANNEL, property='pi-usb')
        for i, (v, mount) in list(self.slots.items()):
            if chr(ord('A')+i) not in status:
                continue
            self.bind(i)
            del self.slots[i]
            if eligible(v, self.roots) != mount:
                notify(v.label+' changed. Check the device in Linux before unplugging.')
                continue
            if not v.disk:
                self.held.add(v)
                notify(v.label+' released by RISC OS. Use Windows Eject before unplugging.')
                continue
            try:
                udisks('unmount', v.node)
            except OSError:
                notify('Do not unplug '+v.label+'. Close open files and try Dismount again.')
                continue
            self.held.add(v)
            if not v.single or v not in set(physical()) or v.dev in mounts():
                notify(v.label+' unmounted. Check other volumes and eject the device in Linux.')
                continue
            try:
                udisks('power-off', v.disk)
                notify(v.label+' was ejected. It is safe to unplug.')
            except OSError:
                notify(v.label+' unmounted. Finish safe removal in Linux before unplugging.')


def monitor(sock, roots, windows):
    sock.settimeout(60)
    with sock.makefile('rb') as stream:
        def receive():
            raw = stream.readline()
            if not raw:
                raise EOFError
            return json.loads(raw)
        if 'QMP' not in receive():
            raise RuntimeError('Missing USB control greeting')
        def command(name, **args):
            sock.sendall(json.dumps(dict(execute=name, arguments=args)).encode()+b'\n')
            while True:
                reply = receive()
                if 'error' in reply:
                    raise RuntimeError(reply['error']['desc'])
                if 'return' in reply:
                    return reply['return']
        command('qmp_capabilities')
        watcher = Watcher(command, roots, windows)
        scan = 0
        last_error = ''
        while True:
            try:
                watcher.ejects()
                if time.monotonic() >= scan:
                    watcher.scan()
                    scan = time.monotonic()+3
                last_error = ''
            except RuntimeError as exc:
                if str(exc) != last_error:
                    notify(str(exc))
                    last_error = str(exc)
            # Detect engine exit without polling the guest.
            if select.select([sock], [], [], 1 if watcher.slots else 3)[0]:
                receive()


def start(args, root, lock, env):
    """A socket pair avoids a public port or a dependency on bridge.sock."""
    env.pop('PI4_WSL_TYPE_FD', None)
    windows = setup_windows()
    if windows:
        metadata, reader = windows_metadata(windows.node[0])
    engine, worker = socket.socketpair()
    if os.fork() == 0:
        engine.close()
        if windows:
            metadata.close()
        lock.close()
        try:
            monitor(worker, (root, Path(args[0]).resolve(), Path(__file__).resolve(),
                             (root/'card.img').resolve(), (root/'sd.qcow2').resolve()), windows)
        except (EOFError, BrokenPipeError, ConnectionResetError):
            pass
        except Exception as exc:
            notify(f'USB unavailable. {exc}')
        finally:
            os._exit(0)
    worker.close()
    if windows:
        type_fd = metadata.detach()
        os.set_inheritable(type_fd, True)
        env['PI4_WSL_TYPE_FD'] = str(type_fd)
    fd = engine.detach()
    os.set_inheritable(fd, True)
    args.extend(['-global', 'vmchannel.usb-direct=on', '-chardev',
                 f'socket,id=usbctl,fd={fd}', '-object', 'monitor-qmp,id=usbmonitor,chardev=usbctl'])
