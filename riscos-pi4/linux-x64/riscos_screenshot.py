#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Linux implementation of Control Bridge's riscos_screenshot via a private QMP socket."""
import argparse
import json
from pathlib import Path
import socket
import struct
import tempfile
import zlib

def png_from_ppm(frame):
    # QEMU built without libpng emits a P6 raster. Preserve every pixel.
    magic, size, depth, pixels = frame.split(b'\n', 3)
    w, h = map(int, size.split())
    if magic != b'P6' or depth != b'255' or not (0 < w <= 8192 and 0 < h <= 8192) or len(pixels) != 3*w*h:
        raise ValueError('Unexpected QEMU framebuffer')
    def chunk(tag, data):
        return struct.pack('>I',len(data))+tag+data+struct.pack('>I',zlib.crc32(tag+data))
    rows = b''.join(b'\0'+pixels[i:i+w*3] for i in range(0,len(pixels),w*3))
    return (b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>2I5B',w,h,8,2,0,0,0))+
            chunk(b'IDAT',zlib.compress(rows))+chunk(b'IEND',b''))

def riscos_screenshot(qmp):
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp).resolve()/'screen.ppm'
        qmp('screendump', filename=str(path), format='ppm')
        return png_from_ppm(path.read_bytes())

def capture(sock):
    with socket.socket(socket.AF_UNIX) as s:
        s.settimeout(15)
        s.connect(sock)
        with s.makefile('rb') as f:
            if 'QMP' not in json.loads(f.readline()):
                raise ValueError('Expected QMP greeting')
            def qmp(name, **args):
                s.sendall(json.dumps({'execute':name, 'arguments':args}).encode()+b'\n')
                while True:
                    packet=json.loads(f.readline())
                    if 'error' in packet:
                        raise RuntimeError(packet['error'])
                    if 'return' in packet:
                        return packet['return']
            qmp('qmp_capabilities')
            return riscos_screenshot(qmp)

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('socket')
    p.add_argument('output',type=Path)
    args=p.parse_args()
    png=capture(args.socket)
    with args.output.open('xb') as f:
        f.write(png)
