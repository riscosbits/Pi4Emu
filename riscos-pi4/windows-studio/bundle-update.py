"""Build the 0.1.1 Windows download from the published 0.1.0 ZIP."""
import argparse
import hashlib
import subprocess
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED

ROOT = Path(__file__).resolve().parents[2]
BASE = "9f0464e179511c5f56d90ad01c32d578bea82270"
KIT = "c6436633f0e734b35abac342dfc0ada3713128346c36cd4976204e71f1c7ebb0"
CLEAN = "af0292b08e5cac6d6c4eed41065ef5c7dfaaa5065c5824a8e5a1e2cfc2bad2c8"
LAB = "c4e750423336bde4bf28956e2facb34d8256d7c9833bd14631f10afc3af03be9"
QEMU = "4a57af59c952805fdb39aaef14e65c89e428613eca692fa2f38c47c87ebf931e"
MANIFEST = "Pi4-Studio-SHA256.txt"


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def git(*args):
    return subprocess.check_output(["git", *args], cwd=ROOT)


def bundle(previous, inputs, output):
    if digest(previous) != KIT or git("status", "--porcelain"):
        raise ValueError("Expected the published 0.1.0 ZIP and a clean checkout")
    if output.exists() or output.with_suffix(".zip.sha256").exists():
        raise FileExistsError(output)
    for name, expected in [("clean.qcow2", CLEAN), ("lab.qcow2", LAB),
                           ("qemu-system-aarch64.exe", QEMU)]:
        if digest(inputs / name) != expected:
            raise ValueError(f"Unverified release input {name}")

    clean = (inputs / "clean.qcow2").read_bytes()
    studio = Path(__file__).parent
    replacements = {
        "Pi4-Studio/qemu-system-aarch64.exe": (inputs / "qemu-system-aarch64.exe").read_bytes(),
        "State/Pi4-531.qcow2": clean,
        "Persistent-kit/Pi4-Studio-clean.qcow2": clean,
        "Persistent-kit/Pi4-Studio-lab.qcow2": (inputs / "lab.qcow2").read_bytes(),
        "Pi4Control.exe": (inputs / "Pi4Control.exe").read_bytes(),
        "Pi4-portable.txt": (studio / "README-Windows.txt").read_bytes(),
        "Pi4-Studio-source.zip": git(
            "archive", "--format=zip", "HEAD", "README.md", "COPYING", "COPYING.LIB",
            "riscos-pi4/windows-studio", "riscos-pi4/blitter", "riscos-pi4/hostnet",
            "ui/dx11.cpp", "ui/dx11.h", "hw/dma/bcm2835_dma.c",
            "hw/misc/riscos_blitter.c", "include/hw/misc/riscos_blitter.h"),
    }
    hashes = {}
    partial = output.with_suffix(".zip.partial")
    with ZipFile(previous) as src, ZipFile(partial, "x", ZIP_DEFLATED, compresslevel=6) as dst:
        def add(name, data):
            dst.writestr("Pi4Emu/" + name, data)
            if not name.endswith("/") and name != MANIFEST:
                hashes[name] = hashlib.sha256(data).hexdigest()

        for entry in src.infolist():
            name = entry.filename.removeprefix("Pi4Emu/")
            if name == MANIFEST:
                continue
            if name == "card.img":
                h = hashlib.sha256()
                with src.open(entry) as card, dst.open(entry.filename, "w", force_zip64=True) as out:
                    while block := card.read(2**20):
                        h.update(block)
                        out.write(block)
                hashes[name] = h.hexdigest()
            elif name in replacements:
                add(name, replacements.pop(name))
            else:
                add(name, src.read(entry))
        if replacements:
            raise ValueError(f"Missing original files: {list(replacements)}")
        add("Pi4Emu-v0.1.1.patch", git("diff", "--binary", BASE, "HEAD"))
        add("GRAPHICS.md", (studio / "GRAPHICS.md").read_bytes())
        add(MANIFEST, "".join(f"{hashes[n]}  {n}\n" for n in sorted(hashes)).encode())
    partial.rename(output)
    checksum = digest(output)
    output.with_suffix(".zip.sha256").write_text(f"{checksum}  {output.name}\n", encoding="ascii")
    print(output, output.stat().st_size, checksum)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("previous", "inputs", "output"):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    bundle(args.previous, args.inputs, args.output)
