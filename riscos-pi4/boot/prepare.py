#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Prepare boot scripts exported from a disposable Pi4Emu SD via HostFS."""
import argparse
import re
from pathlib import Path

ROOT = b"SDFS::0.$.Pi4Boot."
INTERNAL = b"<Boot$Dir>.Resources.Pi4Boot."


def relocate(data):
    """Keep file type, line endings, network settings and unrelated bytes intact."""
    result = re.sub(re.escape(ROOT), lambda _: INTERNAL, data, flags=re.I)
    return result.replace(b"$.Pi4Boot.Original", b"$.!Boot.Resources.Pi4Boot.Original")


def prepare(folder):
    pre = relocate((folder / "PreOld,feb").read_bytes())
    net = relocate((folder / "NetOld,feb").read_bytes())
    for name in (b"HostFS", b"HostFSFiler", b"GVFill", b"HostNet"):
        if not re.search(re.escape(INTERNAL + name) + rb"(?=\s|$)", pre + b"\n" + net, re.I):
            raise ValueError("Missing loader for " + name.decode())
    for data in (pre, net):
        if b"$.pi4boot" in data.lower():
            raise ValueError("Check remaining root references in your exported files")
    outputs = {folder / "NewPre,feb": pre, folder / "NewNet,feb": net}
    if any(p.exists() for p in outputs):
        raise FileExistsError("Use a new staging directory")
    for path, data in outputs.items():
        with path.open("xb") as stream:
            stream.write(data)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path, help="HostFS staging folder with PreOld and NetOld")
    prepare(parser.parse_args().folder)
