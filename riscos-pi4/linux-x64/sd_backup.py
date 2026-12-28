# SPDX-License-Identifier: GPL-2.0-or-later
"""Stopped-instance SD snapshots. Keep the backing image with the backups."""
from datetime import datetime
import hashlib
import os
from pathlib import Path
import re
import secrets
import tempfile

import pi4


NAME = re.compile(r'\d{4}-\d\d-\d\d_\d\d-\d\d-\d\d_(manual|before-restore)_[0-9a-f]{8}')
LAYER = 'sd.qcow2'


def digest(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def sync_dir(path):
    fd = os.open(path, os.O_DIRECTORY | os.O_RDONLY)
    try:
        os.fsync(fd)
    finally:
        os.close(fd)


def snapshots(root, boot='sdfs'):
    store = root/('HostFS-Backups' if boot == 'hostfs' else 'Backups')
    if store.is_symlink() or not store.is_dir():
        return []
    return sorted((p.name for p in store.iterdir()
                   if NAME.fullmatch(p.name) and not p.is_symlink() and p.is_dir()
                   and (p/LAYER).is_file() and (p/'SHA256SUMS').is_file()), reverse=True)


def validate(root, boot):
    if root.stat().st_uid != os.getuid() or root.stat().st_mode & 0o077:
        raise ValueError('Use a private instance directory owned by you (mode 700).')
    for path in [root/pi4.layer(boot), root/('HostFS-Backups' if boot == 'hostfs' else 'Backups')]:
        if path.is_symlink():
            raise ValueError(f'Refusing a symbolic link at {path}.')
    if not (root/pi4.layer(boot)).is_file() or not (root/'card.img').is_file():
        raise ValueError('This desktop needs the selected SD layer and its original card.img.')


def copy_checked(src, dst, expected=None):
    check = hashlib.sha256()
    if src.is_symlink() or not src.is_file():
        raise ValueError('Expected a regular SD layer.')
    with src.open('rb') as source, dst.open('xb') as target:
        os.fchmod(target.fileno(), 0o600)
        head = source.read(4)
        if head != b'QFI\xfb':
            raise ValueError('Unexpected SD layer format.')
        check.update(head)
        target.write(head)
        while chunk := source.read(1024 * 1024):
            check.update(chunk)
            target.write(chunk)
        target.flush()
        os.fsync(target.fileno())
    result = check.hexdigest()
    if expected is not None and expected != result:
        raise ValueError('SD backup checksum mismatch. The current SD was left in place.')
    if digest(dst) != result:
        raise OSError('The SD copy could not be verified.')
    return result


def snapshot_locked(root, base, reason, boot):
    store = root/('HostFS-Backups' if boot == 'hostfs' else 'Backups')
    store.mkdir(mode=0o700, exist_ok=True)
    stamp = datetime.now().strftime('%Y-%m-%d_%H-%M-%S')
    dest = store/f'{stamp}_{reason}_{secrets.token_hex(4)}'
    with tempfile.TemporaryDirectory(dir=store) as tmp:
        stage = Path(tmp)/'new'
        stage.mkdir(mode=0o700)
        checksum = copy_checked(root/pi4.layer(boot), stage/LAYER)
        with (stage/'SHA256SUMS').open('x', encoding='ascii') as out:
            out.write(f'{checksum}  {LAYER}\n{base}  ../../card.img\n')
            out.flush()
            os.fsync(out.fileno())
        sync_dir(stage)
        stage.rename(dest)
        sync_dir(store)
        sync_dir(root)
    return dest


def backup(root, boot='sdfs'):
    validate(root, boot)
    with pi4.acquire(root):
        return snapshot_locked(root, digest(root/'card.img'), 'manual', boot)


def restore(root, name, boot='sdfs'):
    validate(root, boot)
    with pi4.acquire(root):
        if name not in snapshots(root, boot):
            raise ValueError('Choose a backup from this desktop.')
        src = root/('HostFS-Backups' if boot == 'hostfs' else 'Backups')/name
        manifest = src/'SHA256SUMS'
        if manifest.is_symlink() or manifest.stat().st_size > 256:
            raise ValueError('Invalid backup checksums.')
        match = re.fullmatch(r'([0-9a-f]{64})  sd\.qcow2\n([0-9a-f]{64})  \.\./\.\./card\.img\n',
                             manifest.read_text(encoding='ascii'))
        if not match:
            raise ValueError('Invalid backup checksums.')
        layer, base = match.groups()
        if digest(root/'card.img') != base:
            raise ValueError('The SD base image does not match this backup.')
        with tempfile.TemporaryDirectory(dir=root) as tmp:
            candidate = Path(tmp)/LAYER
            copy_checked(src/LAYER, candidate, layer)
            safety = snapshot_locked(root, base, 'before-restore', boot)
            os.replace(candidate, root/pi4.layer(boot))
            sync_dir(root)
        return safety
