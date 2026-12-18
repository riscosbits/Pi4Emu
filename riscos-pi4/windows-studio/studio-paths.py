"""Normalise compiler __FILE__ paths in the unsigned local Windows build.
Only assertion filenames stored in read-only data may be changed. Prefer
-ffile-prefix-map at configure time when creating a new build directory."""
import ctypes
import hashlib
import re
import struct
import sys
from pathlib import Path

EXPECTED='762ecc977e10917b5cfb85019badfbf17794327114046f75fb691b52534561f8'
PREFIX=b'RISCOSQEMUA72-e210a50bca55529c4903b0e51c1ae4ae810f99ce/src/qemu'
def release(src,dst,source_tree):
    data=src.read_bytes()
    if hashlib.sha256(data).hexdigest()!=EXPECTED:raise ValueError("This step only applies to the original local build")
    old=source_tree.resolve().as_posix().encode('utf-8')
    pe=struct.unpack_from('<I',data,60)[0]
    assert data[pe:pe+6]==b'PE\0\0d\x86'
    opt=pe+24
    assert struct.unpack_from('<H',data,opt)[0]==0x20b
    assert struct.unpack_from('<II',data,opt+112+4*8)==(0,0)
    table=opt+struct.unpack_from('<H',data,pe+20)[0]
    sections={}
    for i in range(struct.unpack_from('<H',data,pe+6)[0]):
        off=table+i*40
        name=data[off:off+8].rstrip(b'\0')
        size,start=struct.unpack_from('<II',data,off+16)
        flags=struct.unpack_from('<I',data,off+36)[0]
        sections[name]=(start,start+size,flags)
    lo,hi,flags=sections[b'.rdata']
    assert flags&0xe0000000==0x40000000
    assert len(old)==len(PREFIX) and data.count(old)==2394
    assert data[lo:hi].count(old)==2394
    strings=[v.split(b'\0',1)[0] for v in data[lo:hi].split(old)[1:]]
    assert all(re.fullmatch(rb'/[a-zA-Z0-9_./+-]+\.(h|inc)',v) for v in strings)
    out=bytearray(data[:lo]+data[lo:hi].replace(old,PREFIX)+data[hi:])
    csum=ctypes.c_uint32()
    prior=ctypes.c_uint32()
    calc=ctypes.WinDLL('imagehlp').CheckSumMappedFile
    calc.restype=ctypes.c_void_p
    assert calc((ctypes.c_char*len(out)).from_buffer(out),len(out),ctypes.byref(prior),ctypes.byref(csum))
    struct.pack_into('<I',out,opt+64,csum.value)
    for name,(start,end,kind) in sections.items():
        if name!=b'.rdata': assert data[start:end]==out[start:end]
    assert len(out)==len(data) and b':/users/' not in out.lower()
    if dst.exists(): assert dst.read_bytes()==out
    else:
        with dst.open('xb') as f:f.write(out)
    print("Diagnostic paths",len(strings),"unchanged code SHA256",hashlib.sha256(out[slice(*sections[b'.text'][:2])]).hexdigest())
    print('Release SHA256',hashlib.sha256(out).hexdigest())
if __name__=='__main__':
    release(*(Path(x) for x in sys.argv[1:]))
