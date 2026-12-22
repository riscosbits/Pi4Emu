#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Set up a private Linux Pi4Emu instance from an official SD image and the supplied factory files."""
import argparse
import hashlib
from pathlib import Path
import shutil
import zipfile
import os
import tempfile

FILES = {
    "cmos.bin": "dd7c9859726cec5a61f3cf6c99ea0241a18bf95ed0cff847600b9164ea8abb8c",
    "LICENCES.md": "f3131ee650fe1ea0622870dd1409720ab46d70f6bd80b5b1b60af0b998690969",
    "LICENSE": "cfc7749b96f63bd31c3c42b5c471bf756814053e847c10f3eb003417bc523d30",
    "ReadMe.txt": "3b49d9786c8ba0c0ce43cd152908a5d4c4da4e058a78c089f37ebf4059129cc5",
    "RISCOS.IMG": "f0d5a86aa9dddeda95437b4b02c08615c9e13532c4f0a04ae47fba5cde2c3229",
    "sd.qcow2": "af0292b08e5cac6d6c4eed41065ef5c7dfaaa5065c5824a8e5a1e2cfc2bad2c8"
}
ROOL = '18445efcd0c5d3d39126651563c3b8c7c818a9a63cde3a45be8a188cc9f05866'
CARD = 'ea3ab005e2f13b99036b21b1ab4d45d05c68fb2febbdb64b651cb018129783e0'

def verify(path, digest):
    with path.open('rb') as f:
        if hashlib.file_digest(f, 'sha256').hexdigest() != digest:
            raise ValueError(f'Unexpected SHA-256 for {path}')

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('base', type=Path, help='Original RISCOSPi.5.30.zip or Pi4Emu card.img')
    p.add_argument('folder', type=Path, help='New directory on a Linux filesystem')
    args = p.parse_args()
    root = args.folder
    if root.exists():
        p.error('Choose a new directory to protect existing data')
    seed = Path(__file__).resolve().parent/'factory'
    for name, digest in FILES.items():
        verify(seed/name, digest)
    if ',' in str(root.resolve()):
        p.error('Choose a path without commas')
    zipped = args.base.suffix.lower() == '.zip'
    verify(args.base, ROOL if zipped else CARD)
    os.umask(0o077)
    root.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='.pi4-setup-',dir=root.parent) as tmp:
        stage = Path(tmp)/'new'
        stage.mkdir(mode=0o700)
        card = stage/'card.img'
        if zipped:
            with zipfile.ZipFile(args.base) as archive:
                image = archive.getinfo('ro530-1875M.img')
                if image.file_size > 2**31:
                    raise ValueError('Unexpected base image size')
                with archive.open(image) as src, card.open('xb') as dst:
                    shutil.copyfileobj(src, dst, 1024**2)
                    dst.truncate(2**31)
        else:
            shutil.copyfile(args.base,card)
        verify(card,CARD)
        card.chmod(0o444)
        for name in FILES:
            shutil.copyfile(seed/name,stage/name)
        (stage/'HostFS').mkdir(mode=0o700)
        if root.exists() or root.is_symlink():
            p.error('Choose a new directory to protect existing data')
        stage.rename(root)
    print('Created Linux instance',root.resolve())


if __name__ == '__main__':
    try:
        main()
    except (OSError,ValueError,zipfile.BadZipFile) as exc:
        raise SystemExit(f'Setup failed: {exc}') from exc
