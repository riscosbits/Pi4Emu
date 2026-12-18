"""Package the validated clean Windows kit with the RISC OS Open SD image."""
import argparse
import hashlib
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED

KIT = "e8b1a1e8b63f8a7ad3b20e5fe945639331e7c0004764fd1986986d139e2930bc"
SD = "ea3ab005e2f13b99036b21b1ab4d45d05c68fb2febbdb64b651cb018129783e0"
MANIFEST = "Pi4-Studio-SHA256.txt"


def digest(path):
    with path.open("rb") as src:
        return hashlib.file_digest(src, "sha256").hexdigest()


def bundle(kit, image, dest):
    if digest(kit) != KIT:
        raise ValueError("Expected the clean v0.1.0 Windows kit")
    if dest.exists():
        raise FileExistsError(dest)
    partial = dest.with_suffix(".zip.partial")
    hashes = {}
    with ZipFile(kit) as src, ZipFile(image) as sd, ZipFile(
        partial, "x", ZIP_DEFLATED, compresslevel=6
    ) as out:
        def add(name, data):
            out.writestr("Pi4Emu/" + name, data)
            if not name.endswith("/") and name != MANIFEST:
                hashes[name] = hashlib.sha256(data).hexdigest()

        for name in src.namelist():
            if name not in (MANIFEST, "Pi4-portable.txt"):
                add(name, src.read(name))
        add("Pi4-portable.txt", Path(__file__).with_name("README-Windows.txt").read_bytes())
        add("RISCOSPi-ReadMe.txt", sd.read("ReadMe.txt"))
        # The overlay's virtual disk is larger than the stock 1875 MiB image.
        # Preserve every original sector and zero-fill only the unused tail.
        raw = sd.getinfo("ro530-1875M.img")
        if raw.file_size != 1875 * 1024**2:
            raise ValueError("Unexpected SD image size")
        h = hashlib.sha256()
        with sd.open(raw) as card, out.open("Pi4Emu/card.img", "w", force_zip64=True) as dst:
            for i in range(2048):
                data = card.read(1024**2) if i < 1875 else bytes(1024**2)
                h.update(data)
                dst.write(data)
        if h.hexdigest() != SD:
            raise ValueError("SD checksum mismatch")
        hashes["card.img"] = SD
        add(MANIFEST, "".join(f"{hashes[n]}  {n}\n" for n in sorted(hashes)).encode())
    partial.rename(dest)
    checksum = digest(dest)
    dest.with_suffix(".zip.sha256").write_text(f"{checksum}  {dest.name}\n", encoding="ascii")
    print(dest, dest.stat().st_size, checksum)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("clean_kit", type=Path)
    parser.add_argument("rool_zip", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    bundle(args.clean_kit, args.rool_zip, args.output)
