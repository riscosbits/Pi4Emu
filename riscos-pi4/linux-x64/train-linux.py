#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise an isolated 800x600 startup and Filer session for GCC profiles."""
import sys, subprocess, os, tempfile, shutil, time, json
from pathlib import Path

import pi4


def train(binary,root,card):
    env=dict(os.environ,PI4_ENGINE=str(binary.resolve()),PI4_AUDIO='none',PI4_NET='off',
             PI4_DISPLAY='none',PI4_LINUX_CURSOR='1',PI4_MODE='',PI4_RAM='2')
    with tempfile.TemporaryDirectory(prefix='pi4-train-') as tmp:
        p=Path(tmp)
        for name in ('RISCOS.IMG','cmos.bin','sd.qcow2'):
            shutil.copyfile(root/name,p/name)
        (p/'card.img').symlink_to(card.resolve(strict=True))
        (p/'HostFS').mkdir()
        settings=dict(pi4.DEFAULT,bridge='off',sound='off',network='off')
        args,_=pi4.command(p,settings)
        args[0]=str(binary.resolve())
        args[args.index('-display')+1]='none'
        args[args.index('-audiodev')+1]='none,id=snd0'
        args += ['-qmp','stdio','-no-reboot']
        start=time.monotonic()
        with subprocess.Popen(args,env=env,cwd=p,stdin=subprocess.PIPE,stdout=subprocess.PIPE) as child:
            def q(name,**kw):
                child.stdin.write(json.dumps(dict(execute=name,arguments=kw)).encode()+b'\n')
                child.stdin.flush()
                while True:
                    response=json.loads(child.stdout.readline())
                    if 'error' in response:raise RuntimeError(response)
                    if 'return' in response:return response['return']
            def point(x,y):
                q('input-send-event',events=[dict(type='abs',data=dict(axis=a,value=round(32767*v/n)))
                                              for a,v,n in (('x',x,799),('y',y,599))])
            def button(down):
                q('input-send-event',events=[dict(type='btn',data=dict(button='left',down=down))])
            def click(x,y,count=1):
                point(x,y)
                time.sleep(.4)
                for _ in range(count):
                    button(True)
                    time.sleep(.09)
                    button(False)
                    time.sleep(.08)
                time.sleep(2.2)
            def drag(x,y,u,v):
                point(x,y)
                time.sleep(.3)
                button(True)
                for i in range(1,32):
                    point(x+(u-x)*i/31,y+(v-y)*i/31)
                    time.sleep(.045)
                button(False)
                time.sleep(.65)
            def frame():
                q('screendump',filename='check.ppm',format='ppm')
                return (p/'check.ppm').read_bytes()
            try:
                assert 'QMP' in json.loads(child.stdout.readline())
                q('qmp_capabilities')
                for _ in range(140):
                    time.sleep(2)
                    data=frame()
                    if b'800 600' in data[:20] and len(set(data[-800*45*3::67]))>40:break
                else:raise RuntimeError('Expected a clean 800x600 desktop')
                print('Desktop ready after %.1fs'%(time.monotonic()-start),flush=True)
                time.sleep(6)
                click(74,564)
                before=frame()
                click(51,259,2)
                after=frame()
                if sum(a!=b for a,b in zip(before[::12],after[::12]))<16000:
                    raise RuntimeError('Directory window did not open')
                drag(708,208,708,310)
                drag(708,310,708,208)
                drag(338,115,400,139)
                drag(400,139,338,115)
                point(780,486)
                time.sleep(.35)
                frame()
                print('Completed Filer exercise',flush=True)
            finally:
                if child.poll() is None:
                    try:
                        q('quit')
                        child.wait(timeout=45)
                    except (ValueError,OSError,subprocess.TimeoutExpired):
                        child.kill()
            if child.returncode:raise RuntimeError('Training run failed')

if __name__=='__main__':
    train(*map(Path,sys.argv[1:4]))
