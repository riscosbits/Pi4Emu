#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Compare a paused, diskless Linux machine with the DX11 reference pattern."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


# Same synthetic bytes and palette as riscos-pi4/tools/synthfb-test.py.
def expected(width, height, depth):
    pitch = (width * depth + 7) // 8
    data = bytes((i+(i >> 8)) & 255 for i in range(height*pitch))
    image = bytearray(f'P6\n{width} {height}\n255\n'.encode())
    for y in range(height):
        for x in range(width):
            i = y*pitch + x*depth//8
            if depth <= 8:
                n = (data[i] >> (x*depth & 7)) & ((1 << depth)-1)
                rgb = (n, 3*n & 255, 7*n & 255)
            elif depth == 16:
                word = data[i] | (data[i+1] << 8)
                rgb = ((word >> 11)*255//31, (word >> 5 & 63)*255//63, (word & 31)*255//31)
            else:
                rgb = data[i:i+3]
            image.extend(rgb)
    return image


def check(binary):
    args = [str(binary.resolve(strict=True)), '-M','raspi4b-4k',
            '-cpu','cortex-a72,aarch64=off,x-tcg-fixed-pc=on','-S',
            '-accel','tcg,thread=single','-display','none','-audio','none',
            '-serial','null','-net','none','-monitor','none','-qmp','stdio']
    with tempfile.TemporaryDirectory() as tmp, subprocess.Popen(
            args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, cwd=tmp,
            env=dict(os.environ,PI4_LINUX_CURSOR='1')) as p:
        def command(op, **kw):
            p.stdin.write(json.dumps(dict(execute=op,arguments=kw)).encode()+b'\n')
            p.stdin.flush()
            while True:
                reply = json.loads(p.stdout.readline())
                if 'return' in reply:
                    return reply['return']
                if 'error' in reply:
                    raise RuntimeError(reply['error'])
        try:
            if 'QMP' not in json.loads(p.stdout.readline()):
                raise RuntimeError('No monitor greeting')
            command('qmp_capabilities')
            for depth in (1,2,4,8,16,24,32):
                # Odd width also checks sub-byte pitch and PPM row alignment.
                command('human-monitor-command', **{'command-line':f'synthfb {depth} 379 211'})
                command('screendump',filename='frame.ppm',format='ppm')
                if (Path(tmp)/'frame.ppm').read_bytes() != expected(379,211,depth):
                    raise RuntimeError(f'Colour or pitch mismatch at {depth} bpp')
                print(depth,'bpp OK')
            command('quit')
            p.wait(timeout=15)
        finally:
            if p.poll() is None:
                p.terminate()


if __name__ == '__main__':
    check(Path(sys.argv[1]) if len(sys.argv)>1 else Path(__file__).with_name('qemu-system-aarch64'))
