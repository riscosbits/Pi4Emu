# SPDX-License-Identifier: GPL-2.0-or-later
"""Validate RISC OS Pi images and pair them with CMOS as in Windows Studio Rom.cs."""
import hashlib
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import time
import zipfile
import zlib

from pi4_control import connection

MAX_IMAGE = 64 * 1024 * 1024
OFFSET = 65536
ROM530 = '3cf0268222237851df854450ae142c107e8f8e1ae0c730f0127efa3015d7ee50'
ROM531 = 'f0d5a86aa9dddeda95437b4b02c08615c9e13532c4f0a04ae47fba5cde2c3229'
REFERENCES = {
    ROM530: (106, 'ef398555ae374ee65212cb2493f3205f9e02465771a83c6dceac3dba7fb632e1'),
    ROM531: (105, 'dd7c9859726cec5a61f3cf6c99ea0241a18bf95ed0cff847600b9164ea8abb8c'),
}
UNPLUG = (173,174,175,176,6,7,217,218,219,18,19,9,130,131,141,142,231)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def image_size(data):
    if len(data) < OFFSET + 28 or data[OFFSET:OFFSET+4] != b'OSIm':
        raise ValueError('Choose a Raspberry Pi RISCOS.IMG with an OSIm header.')
    flags, size, _, _, packed = struct.unpack_from('<5I', data, OFFSET+4)
    stored = packed if flags & 1 else size
    if not (OFFSET <= size <= MAX_IMAGE-OFFSET and size % 4 == 0 and
            28 <= stored <= size and OFFSET+stored <= len(data) <= MAX_IMAGE):
        raise ValueError('The Pi ROM is incomplete or has an invalid length.')
    return OFFSET + size


def read_image(path):
    if not path.is_file():
        raise ValueError('Select a regular Pi ROM file.')
    if path.suffix.lower() == '.zip':
        if path.stat().st_size > 2 * MAX_IMAGE:
            raise ValueError('Select the Pi ROM download, not a full SD image.')
        try:
            with zipfile.ZipFile(path) as archive:
                entries = [e for e in archive.infolist()
                           if Path(e.filename).name.upper() == 'RISCOS.IMG' and not e.is_dir()]
                if len(entries) != 1 or entries[0].file_size > MAX_IMAGE:
                    raise ValueError('The ZIP must contain exactly one RISCOS.IMG up to 64 MiB.')
                with archive.open(entries[0]) as f:
                    data = f.read(MAX_IMAGE+1)
        except (zipfile.BadZipFile, RuntimeError, EOFError, zlib.error) as exc:
            raise ValueError(f'Unable to read the ROM ZIP. {exc}') from exc
    else:
        with path.open('rb') as f:
            data = f.read(MAX_IMAGE+1)
    image_size(data)
    return data


def store(root, selection):
    """Pin a selected ROM to its content. Never execute it while saving settings."""
    if (root/selection).resolve() == root/'RISCOS.IMG' and not (root/selection).is_symlink():
        data = read_image(root/'RISCOS.IMG')
        if sha(data) != ROM531:
            raise ValueError('The bundled ROM has changed. Restore it and import updates separately.')
        return 'RISCOS.IMG'
    data = read_image(root/selection)
    key = sha(data)
    if key == ROM531 and (root/'RISCOS.IMG').is_file() and sha(read_image(root/'RISCOS.IMG')) == key:
        return 'RISCOS.IMG'
    library = root/'ROMs'
    folder = library/key
    dest = folder/'RISCOS.IMG'
    if any(p.is_symlink() for p in (library, folder, dest)):
        raise ValueError('Use an ordinary private ROM library.')
    if (root/selection).parent.parent == library and (root/selection) != dest:
        raise ValueError('The ROM library image has changed. Import a clean copy.')
    if dest.exists():
        if sha(read_image(dest)) != key:
            raise ValueError('The saved ROM copy has changed.')
    else:
        library.mkdir(mode=0o700, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=library) as tmp:
            stage = Path(tmp)/'new'
            stage.mkdir(mode=0o700)
            (stage/'RISCOS.IMG').write_bytes(data)
            (stage/'RISCOS.IMG').chmod(0o400)
            stage.rename(folder)
    return str(dest.relative_to(root))


def ether_index(data):
    """Find the longest complete module chain starting with UtilityModule."""
    word = struct.Struct('<I').unpack_from
    best, result = 39, None
    for start in range(OFFSET+64, min(0x80000, len(data)-4)+1, 4):
        pos, count, found = start, 0, None
        while pos+4 <= len(data) and count <= 512:
            size = word(data, pos-4)[0]
            if size == 0:
                if count > best:
                    best, result = count, found
                break
            if size < 32 or size % 4 or size > len(data)-pos:
                break
            title = word(data,pos+16)[0]
            if not 16 < title < size:
                break
            begin = pos+title
            end = data.find(b'\0',begin,min(pos+size,begin+90))
            if end <= begin:
                break
            name = data[begin:end]
            if (not count and name != b'UtilityModule') or any(c<32 or c>126 for c in name):
                break
            if name == b'EtherGENET':
                found = count
            count += 1
            pos += size
    return result


def probe(engine, image, size):
    """Use the Pi HAL to expand a compressed ROM without SD, HostFS or networking."""
    with tempfile.TemporaryDirectory(prefix='pi4-rom-') as work:
        folder = Path(work)
        args = [str(engine), '-M','raspi4b-4k','-cpu','cortex-a72,aarch64=off,x-tcg-fixed-pc=on',
                '-accel','tcg,thread=single','-net','none','-serial','null','-kernel',str(image),
                '-global','hostnet.sockets=off','-global','bcm2835-vchiq.audiodev=snd0',
                '-audiodev','none,id=snd0','-display','none','-monitor','none','-no-reboot',
                '-qmp','unix:bridge.sock,server=on,wait=off']
        with subprocess.Popen(args, cwd=folder, stdin=subprocess.DEVNULL) as child:
            try:
                for _ in range(100):
                    if (folder/'bridge.sock').is_socket():
                        break
                    if child.poll() is not None:
                        raise ValueError('The Pi ROM probe stopped before setup.')
                    time.sleep(.1)
                with connection(folder) as q:
                    for delay in (4.5, 4, 7):
                        time.sleep(delay)
                        try:
                            q('memsave', val=0xfc000000, size=size, filename='image.raw',
                              **{'cpu-index':0})
                        except RuntimeError:
                            continue
                        expanded = (folder/'image.raw').read_bytes()
                        if len(expanded)==size and expanded[OFFSET:OFFSET+4]==b'OSIm':
                            index = ether_index(expanded)
                            if index is not None:
                                return index
            finally:
                if child.poll() is None:
                    child.terminate()
                    try:
                        child.wait(3)
                    except subprocess.TimeoutExpired:
                        child.kill()
    raise ValueError('Cannot pair this Pi ROM with CMOS. Select Bundled ROM or a supported Pi image.')


def cmos_for(template, index):
    if sha(template) != REFERENCES[ROM531][1]:
        raise ValueError('The original Pi4Emu 5.31 CMOS template is required.')
    cmos = bytearray(template)
    for n, enabled in [(105,False),(index,True)]:
        if not 8 <= n < 8+8*len(UNPLUG):
            raise ValueError('EtherGENET lies outside the supported CMOS table.')
        pos, bit = divmod(n-8,8)
        offset = UNPLUG[pos]
        cmos[offset] = (cmos[offset] & ~(1<<bit)) | (int(enabled)<<bit)
    cmos[0xef] = (1+sum(cmos[:0xef])+sum(cmos[0x100:2048])) & 255
    return bytes(cmos)


def pair(root, selected, engine):
    """Called at launch with the instance locked. Do not replace the original pair."""
    image = root/store(root, selected)
    data = read_image(image)
    key = sha(data)
    template = (root/'cmos.bin').read_bytes()
    if image == root/'RISCOS.IMG' and key == ROM531:
        if sha(template) != REFERENCES[key][1]:
            raise ValueError('Bundled ROM and CMOS do not match.')
        return image, 'cmos.bin', key, image_size(data)+OFFSET
    path = image.with_name('cmos.bin')
    if path.is_symlink():
        raise ValueError('Expected a regular CMOS file.')
    if key in REFERENCES:
        index = REFERENCES[key][0]
    elif path.exists():
        # A previously probed pair must match a valid generated CMOS table.
        existing = path.read_bytes()
        index = next((i for i in range(8,8+8*len(UNPLUG)) if cmos_for(template,i)==existing),None)
        if index is None:
            raise ValueError('The saved CMOS has changed.')
    else:
        index = ether_index(data)
        if index is None:
            index = probe(engine, image, image_size(data))
    cmos = cmos_for(template,index)
    if key in REFERENCES and sha(cmos) != REFERENCES[key][1]:
        raise ValueError('The generated CMOS does not match the reference ROM.')
    if path.exists():
        if path.read_bytes() != cmos:
            raise ValueError('The saved CMOS does not match this image.')
    else:
        with tempfile.NamedTemporaryFile(dir=path.parent,delete=False) as f:
            f.write(cmos)
            f.flush()
            os.fsync(f.fileno())
        os.replace(f.name,path)
    return image, str(path.relative_to(root)), key, image_size(data)+OFFSET
