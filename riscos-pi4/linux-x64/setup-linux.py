#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Set up a private Linux Pi4Emu instance from an official SD image and the supplied factory files."""
import argparse
import hashlib
import http.client
import signal
import urllib.request
import urllib.error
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
    "sd.qcow2": "c01d9666bf5577ce119195b412726223386be99cb39eaecf8eca0035704aa309",
    "hostfs.qcow2": "cca1d3ee53dd6c3cf821f52dacbcb8a76c187c307fb808e8338ebbc92cda0f99"
}
ROOL = '18445efcd0c5d3d39126651563c3b8c7c818a9a63cde3a45be8a188cc9f05866'
CARD = 'ea3ab005e2f13b99036b21b1ab4d45d05c68fb2febbdb64b651cb018129783e0'
URL = 'https://www.riscosopen.org/zipfiles/platform/raspberry-pi/RISCOSPi.5.30.zip?1715888400'
ARCHIVE_SIZE = 162595146


class SecureRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        if not newurl.lower().startswith('https://'):
            raise ValueError('RISC OS Open redirected to an insecure URL.')
        return super().redirect_request(req, fp, code, msg, headers, newurl)


def download(path):
    print('Connecting to RISC OS Open…', flush=True)
    request = urllib.request.Request(URL, headers={'User-Agent':'Pi4Emu/0.1.6'})
    opener = urllib.request.build_opener(SecureRedirect())
    total = 0
    previous = -1
    try:
        with opener.open(request, timeout=30) as src, path.open('xb') as dst:
            length = src.headers.get('Content-Length')
            if src.status != 200 or (length is not None and length != str(ARCHIVE_SIZE)):
                raise ValueError('Unexpected response from RISC OS Open. Check the download or use a local file.')
            while block := src.read(128 * 1024):
                total += len(block)
                if total > ARCHIVE_SIZE:
                    raise ValueError('The downloaded ZIP exceeds the expected size.')
                dst.write(block)
                progress = total * 100 // ARCHIVE_SIZE
                if progress != previous:
                    print(f'Downloading RISC OS Pi 5.30… {progress}%', flush=True)
                    previous = progress
    except (urllib.error.URLError, http.client.HTTPException, TimeoutError, ConnectionError) as exc:
        raise ValueError(f'Download failed ({exc}). Retry or choose a local file.') from exc
    if total != ARCHIVE_SIZE:
        raise ValueError('The download was incomplete. Retry or choose a local file.')

def verify(path, digest):
    with path.open('rb') as f:
        if hashlib.file_digest(f, 'sha256').hexdigest() != digest:
            raise ValueError(f'Unexpected SHA-256 for {path}')

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--download', action='store_true', help='Download the official SD image from RISC OS Open')
    p.add_argument('base', type=Path, nargs='?', help='Original RISCOSPi.5.30.zip or Pi4Emu card.img')
    p.add_argument('folder', type=Path, help='New directory on a Linux filesystem')
    args = p.parse_args()
    if args.download == (args.base is not None):
        p.error('Specify either --download or a local ZIP or card.img')
    root = args.folder
    if root.exists() or root.is_symlink():
        p.error('Choose a new directory to protect existing data')
    seed = Path(__file__).resolve().parent/'factory'
    for name, digest in FILES.items():
        verify(seed/name, digest)
    if ',' in str(root.resolve()):
        p.error('Choose a path without commas')
    os.umask(0o077)
    root.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='.pi4-setup-',dir=root.parent) as tmp:
        base = args.base
        if args.download:
            if shutil.disk_usage(tmp).free < 2**31 + ARCHIVE_SIZE + 32 * 1024**2:
                raise ValueError('Free at least 3 GB for the download and desktop.')
            base = Path(tmp)/'RISCOSPi.5.30.zip'
            download(base)
        zipped = base.suffix.lower() == '.zip'
        print('Checking the ZIP…' if zipped else 'Checking the base card…', flush=True)
        verify(base, ROOL if zipped else CARD)
        stage = Path(tmp)/'new'
        stage.mkdir(mode=0o700)
        card = stage/'card.img'
        print('Preparing the 2 GiB base card…', flush=True)
        if zipped:
            with zipfile.ZipFile(base) as archive:
                image = archive.getinfo('ro530-1875M.img')
                if image.file_size != 1875 * 1024**2:
                    raise ValueError('Unexpected base image size')
                with archive.open(image) as src, card.open('xb') as dst:
                    shutil.copyfileobj(src, dst, 1024**2)
                    dst.truncate(2**31)
        else:
            shutil.copyfile(base,card)
        print('Verifying card.img…', flush=True)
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
    # GUI cancellation interrupts blocking network reads and unwinds the
    # temporary directory context before the launcher offers another try.
    signal.signal(signal.SIGINT, signal.default_int_handler)
    try:
        main()
    except KeyboardInterrupt:
        raise SystemExit('Setup cancelled.')
    except (OSError,ValueError,zipfile.BadZipFile) as exc:
        raise SystemExit(f'Setup failed: {exc}') from exc
