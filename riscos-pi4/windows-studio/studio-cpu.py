"""Compare two Windows Pi4Emu engines with identical fixed-PC ARM code.

Run with the paths to the reference and candidate QEMU executables.
Uses no ROM, SD image, network, HostFS or desktop. Each pair boots paused.
Only the vCPU thread belonging to the new QEMU child is measured.
"""
import argparse
import ctypes
from ctypes import wintypes
from contextlib import contextmanager, ExitStack
import json
from pathlib import Path
import re
from statistics import median
import struct
import subprocess
from tempfile import TemporaryDirectory
import time


def words(*items):
    return struct.pack('<' + 'I' * len(items), *items)


def workloads():
    # r0 counts iterations. BL from 0x80008 calls a function at 0x80800.
    branch = words(0xe3a00000, 0xe2800001, 0xeb0001fc, 0xeafffffc)
    yield 'call', branch.ljust(2048, b'\0') + words(0xe0211000, 0xe0822001,
                                                   0xe12fff1e)

    # Set SP to 0x200080 and r9 to 0x80c00 on the executing page.
    # ADD r0,r0,#1 / TST / ADDNE / ADDEQ / BL / B. Use the same
    # sequence with two different subroutines.
    loop = words(0xe3a00000, 0xe3a08602, 0xe288d080, 0xe3a09702,
                 0xe2899b03, 0xe2800001, 0xe3100001, 0x12844001,
                 0x02855002, 0xeb000000, 0xeafffff9)
    # STMFD sp!,{r0-r7,lr} / LDMFD sp!,{r0-r7,pc}
    yield 'stack', loop + words(0xe92d40ff, 0xe8bd80ff)
    # STR r0,[r9] / LDR r4,[r9] / BX lr
    yield 'shared', loop + words(0xe5890000, 0xe5994000, 0xe12fff1e)


@contextmanager
def start(exe, folder):
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    kernel.OpenThread.restype = wintypes.HANDLE
    args = [str(exe), '-M', 'raspi4b-4k', '-cpu',
            'cortex-a72,aarch64=off,x-tcg-fixed-pc=on',
            '-bios', 'loop.bin', '-device',
            'loader,file=park.bin,addr=0x90000,force-raw=on',
            '-display', 'none', '-serial', 'null', '-audio', 'none',
            '-net', 'none', '-qmp', 'stdio', '-S', '-accel', 'tcg,thread=single',
            '-device', 'loader,addr=0x80000,cpu-num=0']
    for i in (1, 2, 3):
        args += ['-device', f'loader,addr=0x90000,cpu-num={i}']
    with subprocess.Popen(args, cwd=folder, stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE,
                          creationflags=subprocess.CREATE_NO_WINDOW) as child:
        def cmd(name, **args):
            request = dict(execute=name, arguments=args)
            child.stdin.write(json.dumps(request).encode() + b'\n')
            child.stdin.flush()
            while True:
                reply = json.loads(child.stdout.readline())
                if 'return' in reply:
                    return reply['return']
                if 'error' in reply:
                    raise RuntimeError(reply)

        def registers():
            out = cmd('human-monitor-command',
                      **{'command-line': 'info registers', 'cpu-index': 0})
            return [int(x, 16) for x in re.findall(r'\bR\d\d=([0-9a-fA-F]+)', out)]

        def cycles():
            value = ctypes.c_ulonglong()
            if not kernel.QueryThreadCycleTime(thread, ctypes.byref(value)):
                raise ctypes.WinError()
            return value.value

        def measure(duration):
            before = registers()[0]
            start = time.perf_counter()
            first = cycles()
            cmd('cont')
            time.sleep(duration)
            cmd('stop')
            used = cycles() - first
            elapsed = time.perf_counter() - start
            regs = registers()
            trips = (regs[0] - before) & 0xffffffff
            if trips < 1000 or not 0x80000 <= regs[15] < 0x81000:
                raise RuntimeError(f'Unexpected guest state {regs}')
            return used / trips, trips / elapsed / 1e6

        thread = None
        try:
            if 'QMP' not in json.loads(child.stdout.readline()):
                raise RuntimeError('Missing QMP greeting')
            cmd('qmp_capabilities')
            tid = cmd('query-cpus-fast')[0]['thread-id']
            thread = wintypes.HANDLE(kernel.OpenThread(0x800, False, tid))
            if not thread or kernel.GetProcessIdOfThread(thread) != child.pid:
                raise RuntimeError('Cannot identify the private guest CPU thread')
            yield measure
        finally:
            if thread:
                kernel.CloseHandle(thread)
            if child.poll() is None:
                try:
                    child.stdin.write(b'{"execute":"quit"}\n')
                    child.stdin.flush()
                    child.wait(timeout=8)
                except (OSError, subprocess.TimeoutExpired):
                    if child.poll() is None:
                        child.kill()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference', type=Path)
    parser.add_argument('candidate', type=Path)
    args = parser.parse_args()
    programs = [p.resolve(strict=True) for p in (args.reference, args.candidate)]
    with TemporaryDirectory(prefix='pi4-cpu-') as folder:
        path = Path(folder)
        (path / 'park.bin').write_bytes(words(0xe320f003, 0xeafffffd))
        for kind, code in workloads():
            (path / 'loop.bin').write_bytes(code)
            results = [[], []]
            with ExitStack() as stack:
                runs = [stack.enter_context(start(exe, path)) for exe in programs]
                time.sleep(16)
                for run in runs:
                    run(0.25)
                for rep in range(4):
                    for index in (rep % 2, 1 - rep % 2):
                        results[index].append(runs[index](1.5))
            for name, data in zip(('reference', 'candidate'), results):
                cpu, rate = map(median, zip(*data))
                print(f'{kind:6} {name:9} {cpu:7.2f} host cycles/trip  '
                      f'{rate:6.2f} million trips/s', flush=True)


if __name__ == '__main__':
    main()
