"""Relocate the backing name of the two known private, clean QCOW2
templates in memory. The source files are never opened for modification."""
from pathlib import Path
import hashlib
import struct
import sys

CLEAN='3853f5dd599397bb1a1240e2c748c634fc280e563e67fd2fe9c860f17476be82'
LAB='db6e5972ef64248a85270435fcac8d29e32e5c7653aab87e0c5239155faaf535'

def portable(source,expected):
    data=bytearray(Path(source).read_bytes())
    if hashlib.sha256(data).hexdigest()!=expected or expected not in (CLEAN,LAB):
        raise ValueError("Use the unmodified Studio template, never a live SD")
    if data[:4]!=b'QFI\xfb':raise ValueError("Expected a QCOW2 overlay")
    start,count=struct.unpack_from('>QI',data,8)
    if not (start==280 and count==39 and data[start:start+count].endswith(b'/card.img')):
        raise ValueError("Unexpected backing image name")
    name=b'card.img'
    # Retain every offset and allocation. Clear the old name's tail.
    struct.pack_into('>I',data,16,len(name))
    data[start:start+count]=name.ljust(count,b'\0')
    if b':/users/' in data.lower() or b':\\users\\' in data.lower():
        raise ValueError("Personal path in template")
    return bytes(data)

if __name__=='__main__':
    src,out=map(Path,sys.argv[1:])
    out.mkdir(exist_ok=True)
    for name,digest in [('Pi4-Studio-clean.qcow2',CLEAN),('Pi4-Studio-lab.qcow2',LAB)]:
        result=portable(src/name,digest)
        print(name,len(result),hashlib.sha256(result).hexdigest())
        if (out/name).exists() and (out/name).read_bytes()==result: continue
        with (out/name).open('xb') as f:f.write(result)
