"""Build the standalone Pi4Emu 0.1.0 HostNet fix from the original 6.00 module."""
import argparse
import hashlib
from pathlib import Path
import struct
import subprocess
import tempfile

ORIGINAL = "014f0bcef62ddf57dcf691d478568ada295030cd51f4504b58b23864df57abb4"
UPDATED = "34c5afb6439c8f1b28cec958e0cca8bb29dd740fc23abe201835996eae247214"


def build(module, llvm):
    if hashlib.sha256(module).hexdigest() != ORIGINAL:
        raise ValueError("Expected the original HostNet 6.00 from Pi4Emu 0.1.0")
    source = Path(__file__).with_name("recv-pages.s").read_bytes()
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        asm, obj, raw = (root / ("recv." + ext) for ext in ("s", "o", "bin"))
        asm.write_bytes(b".set HN_LEGACY,1\n" + source)
        subprocess.run([llvm / "clang", "--target=armv7a-none-eabi",
                        "-c", asm, "-o", obj], check=True)
        subprocess.run([llvm / "llvm-objcopy", "-O", "binary",
                        "--only-section=.text", obj, raw], check=True)
        code = raw.read_bytes()

    # The original module, SWI table and static workspace stay in place.
    # Only the SWI entry is redirected. Return via an ARM B relative to PC+8.
    entry = struct.unpack_from("<I", module, 32)[0]
    result = bytearray(module + code)
    struct.pack_into("<I", result, 32, len(module))
    delta = entry - (len(result) - 4 + 8)
    struct.pack_into("<I", result, len(result) - 4, 0xEA000000 | ((delta // 4) & 0xFFFFFF))
    result[0x44:0x50] = b"HostNet\t6.01"
    if hashlib.sha256(result).hexdigest() != UPDATED:
        raise ValueError("Build differs from the validated HostNet fix")
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("original", type=Path)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--llvm", type=Path, required=True, help="LLVM bin directory")
    args = parser.parse_args()
    data = build(args.original.read_bytes(), args.llvm)
    with args.destination.open("xb") as output:
        output.write(data)
