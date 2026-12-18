"""Train an instrumented MinGW build on a private RISC OS 5.31 desktop.
The source card must be qcow2 with a working backing chain. QEMU writes to
a temporary overlay. The HostFS share is created under a temporary directory.
No desktop automation, snapshots of guest RAM or user keyboard are used.
"""
from pathlib import Path
import argparse
import json
import math
import subprocess as sp
import tempfile
import time

def main():
    ap = argparse.ArgumentParser(description=__doc__)
    for name in ['exe', 'rom', 'cmos', 'card']:
        ap.add_argument(name, type=Path)
    ap.add_argument('--seconds', type=int, default=175,
                    help='Time to allow for startup before mouse input')
    ap.add_argument('--save-frame', type=Path,
                    help='Optional final QMP screendump in PPM format')
    ap.add_argument('--dma-log', type=Path,
                    help='Optional 2D DMA transfer log during input')
    args = ap.parse_args()
    for file in (args.exe, args.rom, args.cmos, args.card):
        if not file.is_file():
            ap.error(f'Missing {file}')
    with args.card.open('rb') as f:
        if f.read(4) != b'QFI\xfb':
            ap.error('Expected an existing QCOW2 overlay')
    if args.save_frame and args.save_frame.exists():
        ap.error('Choose a new path for the optional frame')
    def escape(path):
        return str(path.resolve()).replace(',', ',,')
    with tempfile.TemporaryDirectory(prefix='pi-train-', dir=Path.cwd()) as tmp:
        share = Path(tmp) / 'share'
        share.mkdir()
        for i in range(100):
            (share / ('Test%03d,fff' % i)).write_bytes(b'RISC OS desktop compiler training\r')
        cmdline = [
            str(args.exe.resolve()), '-M', 'raspi4b-4k',
            '-cpu', 'cortex-a72,aarch64=off,x-tcg-fixed-pc=on',
            '-accel', 'tcg,thread=single', '-display', 'none',
            '-serial', 'null', '-net', 'none', '-kernel', str(args.rom.resolve()),
            '-device', f'loader,file={escape(args.cmos)},addr=0x510000,force-raw=on',
            '-global', 'bcm2835-fb.reverse-pixel-order=on',
            '-global', 'bcm2835-property.mode=1920x1080',
            '-global', 'bcm2835-vsyncgen.hz=60',
            '-global', 'bcm2838-peripherals.vmchannel-root='+str(share.resolve()),
            '-global', 'hostnet.sockets=on', '-audiodev', 'none,id=snd0',
            '-global', 'bcm2835-vchiq.audiodev=snd0',
            '-drive', f'file={escape(args.card)},if=sd,format=qcow2,snapshot=on',
            '-qmp', 'stdio'
        ]
        for device in ('usb-hub,bus=usb-bus.0,port=1,ports=2',
                       'usb-kbd,bus=usb-bus.0,port=1.1',
                       'usb-tablet,bus=usb-bus.0,port=1.2'):
            cmdline += ['-device', device]
        if args.dma_log:
            if args.dma_log.exists():
                ap.error('Choose a new DMA log file')
            cmdline += ['-D',str(args.dma_log.resolve())]
        with sp.Popen(cmdline, stdin=sp.PIPE, stdout=sp.PIPE, cwd=tmp,
                      creationflags=getattr(sp, 'CREATE_NO_WINDOW', 0)) as p:
            def qmp(op, **values):
                p.stdin.write(json.dumps(dict(execute=op, arguments=values)).encode()+b'\n')
                p.stdin.flush()
                while True:
                    reply = p.stdout.readline()
                    if not reply:
                        raise RuntimeError('QEMU exited during training')
                    result = json.loads(reply)
                    if 'error' in result:
                        raise RuntimeError(result['error'])
                    if 'return' in result:
                        return result['return']
            def event(kind, **values):
                return dict(type=kind, data=values)
            def point(x, y):
                qmp('input-send-event', events=[
                    event('abs', axis=a, value=int(32767*b))
                    for a,b in zip('xy', (x, y))])
            def button(which, state):
                qmp('input-send-event', events=[event('btn', button=which, down=state)])
            def click(x, y, which='left'):
                point(x,y)
                time.sleep(.6)
                button(which,True)
                time.sleep(.18)
                button(which,False)
                time.sleep(4)
            try:
                if 'QMP' not in json.loads(p.stdout.readline()):
                    raise RuntimeError('Expected QMP greeting')
                qmp('qmp_capabilities')
                print('Collecting desktop profile from temporary SD', flush=True)
                try:
                    p.wait(timeout=args.seconds)
                    raise RuntimeError('Emulator exited at startup')
                except sp.TimeoutExpired:
                    pass
                mode = qmp('qom-get', path='/machine/soc/peripherals/fb',
                           property='active-mode')
                print('Guest framebuffer', mode, flush=True)
                if mode != '1920x1080x32':
                    raise RuntimeError('Use an SD with Native or 1920x1080 selected')
                if args.dma_log:
                    qmp('trace-event-set-state',name='bcm2835_dma_2d',enable=True)
                click(30/1919, 1055/1079)
                # Repeated NetSurf title-bar moves and scrolling over
                # a Filer directory. All input stays inside this guest.
                point(806/1919, 229/1079)
                time.sleep(.4)
                button('left',True)
                try:
                    time.sleep(.2)
                    for i in range(360):
                        t = i * math.pi / 60
                        point((806 + 290 * (1 - math.cos(t))) / 1919,
                              (229 + 32 * math.sin(2*t)) / 1079)
                        time.sleep(.015)
                finally:
                    button('left',False)
                point(174/1919, 805/1079)
                time.sleep(.5)
                for i in range(48):
                    which = 'wheel-down' if i % 24 < 12 else 'wheel-up'
                    button(which, True)
                    button(which, False)
                    time.sleep(.075)
                click(.48, .47, 'middle')
                if args.save_frame:
                    qmp('screendump', filename=str(args.save_frame.resolve()))
            finally:
                if p.poll() is None:
                    try:
                        qmp('quit')
                        p.wait(timeout=65)
                    finally:
                        if p.poll() is None:
                            p.kill()
                if p.wait():
                    raise RuntimeError(f'QEMU exited with code {p.returncode}')
        print('Training finished')

if __name__ == '__main__':
    main()
