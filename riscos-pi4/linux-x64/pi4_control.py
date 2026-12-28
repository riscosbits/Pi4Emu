#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Control the Linux guest using its private local monitor socket."""
import argparse
import hashlib
import base64
from contextlib import contextmanager
import json
import os
from pathlib import Path
import socket
import time
from riscos_screenshot import riscos_screenshot

# UK keyboard, following riscos-pi4/tools/keys.py.
KEYS = {c: (c, False) for c in '0123456789abcdefghijklmnopqrstuvwxyz'}
KEYS.update({c.upper(): (c, True) for c in 'abcdefghijklmnopqrstuvwxyz'})
KEYS.update({' ': ('spc', False), '\n': ('ret', False), '\t': ('tab', False)})
for plain, upper, code in [
        ('.','>','dot'), (',','<','comma'), ('/','?','slash'), ('-','_','minus'),
        ('=','+','equal'), (';',':','semicolon'), ("'",'@','apostrophe'),
        ('[','{','bracket_left'), (']','}','bracket_right'), ('#','~','backslash'),
        ('\\','|','less')]:
    KEYS[plain], KEYS[upper] = (code, False), (code, True)
for key, ch in enumerate(')!"£$%^&*('):
    KEYS[ch] = (str(key), True)


@contextmanager
def connection(folder):
    path = Path(folder).resolve()
    if path.stat().st_uid != os.getuid() or path.stat().st_mode & 0o077:
        raise PermissionError('Use a private instance folder owned by you (mode 700)')
    with socket.socket(socket.AF_UNIX) as sock:
        sock.settimeout(20)
        # Relative sockets also work in instance paths longer than sun_path.
        prev = os.getcwd()
        try:
            os.chdir(path)
            sock.connect('bridge.sock')
        finally:
            os.chdir(prev)
        with sock.makefile('rb') as stream:
            if 'QMP' not in json.loads(stream.readline()):
                raise RuntimeError('Missing QMP greeting')
            def command(name, **args):
                sock.sendall(json.dumps(dict(execute=name, arguments=args)).encode() + b'\n')
                while True:
                    response = json.loads(stream.readline())
                    if 'error' in response:
                        raise RuntimeError(response['error']['desc'])
                    if 'return' in response:
                        return response['return']
            command('qmp_capabilities')
            yield command


def mode(q):
    return q('qom-get', path='/machine/soc/peripherals/fb', property='active-mode')


def mouse(q, action, coords, button='left', duration=.6):
    w, h, _ = map(int, mode(q).split('x'))
    if len(coords) != (4 if action == 'drag' else 2):
        raise ValueError('Use X Y and, for a drag, END_X END_Y')
    for x, y in zip(coords[::2], coords[1::2]):
        if not (0 <= x < w and 0 <= y < h):
            raise ValueError(f'Position outside {w}x{h} desktop')
    def move(x, y):
        q('input-send-event', events=[
            dict(type='abs', data=dict(axis=a, value=round(32767*v/max(n-1,1))))
            for a, v, n in [('x', x, w), ('y', y, h)]])
    def press(down):
        q('input-send-event', events=[dict(type='btn', data=dict(button=button,down=down))])
    x, y = coords[:2]
    move(x, y)
    if action == 'move':
        return
    time.sleep(.2)
    for count in range(2 if action == 'double' else 1):
        press(True)
        try:
            time.sleep(.075)
            if action == 'drag':
                steps = max(1, round(duration * 45))
                for j in range(1, steps+1):
                    move(x+(coords[2]-x)*j/steps, y+(coords[3]-y)*j/steps)
                    time.sleep(duration/steps)
                time.sleep(.08)
        finally:
            press(False)
        time.sleep(.075)


def key(q, code, shift=False):
    def send(code, down):
        q('input-send-event', events=[dict(type='key',data=dict(
            key=dict(type='qcode',data=code),down=down))])
    if shift:
        send('shift', True)
    try:
        if shift:
            time.sleep(.04)
        send(code, True)
        try:
            time.sleep(.08)
        finally:
            send(code, False)
        time.sleep(.055)
    finally:
        if shift:
            send('shift', False)
            time.sleep(.04)


def type_text(q, text):
    sequence = [KEYS[c] for c in text.replace('\r\n','\n').replace('\r','\n')]
    for code, shifted in sequence:
        key(q, code, shifted)


DOOR = '/machine/soc/peripherals/vmchannel'
MODULE = 'PiControl,ffa'
MODULE_SHA = 'dcc65d8adfd2a725b4d706bad6369ac523d3c84dabbe70855600b9a01d81ba0e'


def channel(q):
    return q('qom-get', path=DOOR, property='pi-result')


def state(reply):
    return 'finished' if reply.startswith('done:') else reply


def submit(q, command):
    q('qom-set', path=DOOR, property='pi-command', value=command)


def prepare_module(root):
    here = Path(__file__).resolve().parent
    module = here/MODULE
    if not module.exists():
        module = here.parent/'windows-studio'/'studio'/MODULE
    data = module.read_bytes()
    if hashlib.sha256(data).hexdigest() != MODULE_SHA:
        raise ValueError('The supplied PiControl module failed verification.')
    share = root/'HostFS'
    if share.is_symlink() or not share.is_dir():
        raise ValueError('Expected a private HostFS directory.')
    # RISC OS names are case insensitive and filetype suffixes are hidden.
    # Reuse the installed module on a seeded share. Do not overwrite a
    # different module or follow links out of the shared tree.
    if (share/'!Boot').is_dir():
        for rel in ('!Boot/Choices/Boot/PreDesk', '!Boot/Resources/Pi4Boot'):
            directory = share/rel
            if directory.resolve() != directory or not directory.is_dir():
                continue
            if rel.endswith('PreDesk'):
                path = directory/'ZPi4Ctl,ffa'
                if path.is_file() and not path.is_symlink() and path.read_bytes() == data:
                    return 'hostfs:$.!boot.choices.boot.predesk.zpi4ctl'
            else:
                share = directory
    dest = share/MODULE
    for path in share.iterdir():
        if path.name.partition(',')[0].casefold() != 'picontrol':
            continue
        if (path != dest or path.is_symlink() or not path.is_file() or
                path.stat().st_size != len(data) or path.read_bytes() != data):
            raise ValueError('A different PiControl exists in HostFS. The file was left untouched.')
    if not dest.exists():
        with dest.open('xb') as f:
            f.write(data)
    if share != root/'HostFS':
        return 'hostfs:$.!boot.resources.pi4boot.picontrol'
    return 'hostfs:$.picontrol'


def connect_guest(q, root):
    if not q('query-status')['running']:
        raise RuntimeError('Resume the desktop before connecting.')
    status = state(channel(q))
    if status == 'disabled':
        raise RuntimeError('Enable Control Bridge and start the updated Linux engine.')
    if status != 'offline':
        return status
    module = prepare_module(root)
    key(q,'f12')
    time.sleep(.9)
    type_text(q,'rmload '+module+'\n')
    for _ in range(65):
        time.sleep(.1)
        if channel(q) == 'ready':
            time.sleep(.3)
            key(q,'ret')
            time.sleep(.4)
            return 'ready'
    raise RuntimeError('PiControl did not answer. Check the guest and double-click PiControl in HostFS.')


def collect(q, reply):
    if not reply.startswith('done:'):
        raise RuntimeError(f'No result available. PiControl is {state(reply)}.')
    _, code, truncated, encoded = reply.split(':',3)
    output = base64.b64decode(encoded,validate=True).decode('latin1')
    output = output.replace('\n\r','\n').replace('\r\n','\n').replace('\r','\n')
    result = dict(return_code=int(code),output=output,truncated=truncated=='1')
    submit(q,'')
    return result


def run_guest(q, line, timeout=10):
    if not line.strip() or len(line)>1023 or any(not ' ' <= c <= '~' for c in line):
        raise ValueError('Use one printable ASCII command of up to 1,023 characters.')
    if not q('query-status')['running']:
        raise RuntimeError('Resume the desktop before sending a command.')
    status = state(channel(q))
    if status != 'ready':
        hint = 'Use result first.' if status=='finished' else 'Use connect on an idle desktop.' if status=='offline' else 'Check status.'
        raise RuntimeError(f'PiControl is {status}. {hint}')
    submit(q,line)
    deadline = time.monotonic()+timeout
    while True:
        time.sleep(.05)
        reply = channel(q)
        if reply.startswith('done:'):
            return collect(q,reply)
        if reply not in ('queued','running'):
            raise RuntimeError('PiControl stopped before the command completed.')
        if time.monotonic() >= deadline:
            # Keep late results available. Never clear a command racing to completion.
            raise TimeoutError('Command may still run. Check status and use result to collect its reply.')




def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('instance', type=Path)
    sub = parser.add_subparsers(dest='action', required=True)
    for choice in ['status','pause','resume']:
        sub.add_parser(choice)
    sub.add_parser('connect',help='Load PiControl with F12 on an idle desktop')
    sub.add_parser('result',help='Collect a late command reply')
    run = sub.add_parser('run',help='Run one non-interactive RISC OS command')
    run.add_argument('line')
    run.add_argument('--timeout',type=int,default=10)
    sub.add_parser('screenshot').add_argument('output', type=Path)
    sub.add_parser('key').add_argument('code', help='QEMU key code, e.g. f12 or ret')
    sub.add_parser('type').add_argument('text', help='UK keyboard text, no implicit Return')
    for name in ['move','click','double','drag']:
        m = sub.add_parser(name)
        m.add_argument('coords', type=int, nargs=4 if name=='drag' else 2)
        m.add_argument('--button', choices=['left','middle','right'], default='left')
    args = parser.parse_args()
    if args.action == 'run' and not 1 <= args.timeout <= 120:
        parser.error('Use a timeout between 1 and 120 seconds.')
    with connection(args.instance) as q:
        if args.action == 'status':
            print(q('query-status')['status'], mode(q),
                  q('query-memory-size-summary')['base-memory']//(1024**2), 'MiB',
                  'PiControl',state(channel(q)))
        elif args.action == 'connect':
            print('PiControl',connect_guest(q,args.instance.resolve()))
        elif args.action in ('run','result'):
            reply = run_guest(q,args.line,args.timeout) if args.action=='run' else collect(q,channel(q))
            print(json.dumps(reply,ensure_ascii=True))
        elif args.action == 'screenshot':
            image = riscos_screenshot(q)
            with args.output.open('xb') as f:
                f.write(image)
        elif args.action in ('pause','resume'):
            q('stop' if args.action == 'pause' else 'cont')
        elif args.action == 'type':
            type_text(q, args.text)
        elif args.action == 'key':
            key(q, args.code)
        else:
            mouse(q, args.action, args.coords, args.button)


if __name__ == '__main__':
    try:
        main()
    except (OSError, RuntimeError, ValueError, KeyError) as exc:
        raise SystemExit(f'Pi4 control failed: {exc}') from exc
