"""Run studio-map.s on a paused diskless Pi 4. Test code only."""
import json,time,re,sys,subprocess as sp,ctypes
from pathlib import Path

def usage(p):
    results=(ctypes.c_uint64*4)()
    ok=ctypes.windll.kernel32.GetProcessTimes(ctypes.c_void_p(int(p._handle)),
                    *(ctypes.byref(results,i*8) for i in range(4)))
    if not ok:raise ctypes.WinError()
    return (results[2]+results[3])*1.e-7

def run(exe,el1=True):
    args=[str(exe.resolve()),'-M','raspi4b-4k','-cpu','cortex-a72,aarch64=off,x-tcg-fixed-pc=on'+
            (',has_el3=off,has_el2=off' if el1 else ''),'-accel','tcg,thread=single',
          '-bios',str(Path('studio-map.bin').resolve()),'-display','none',
          '-audio','none','-serial','null','-net','none','-S','-qmp','stdio',
          '-device','loader,addr=0x80000,cpu-num=0']
    for n in [1,2]:
        args+=['-device',f'loader,data=0xe12fff1ee3a0800{n},data-len=8,addr={n<<20}']
    args+=['-device','loader,addr=0x90000,data=0xeafffffde320f003,data-len=8']
    for n in [1,2,3]:args+=['-device',f'loader,addr=0x90000,cpu-num={n}']
    with sp.Popen(args,stdin=-1,stdout=-1,creationflags=sp.CREATE_NO_WINDOW,
                  cwd=exe.resolve().parent,text=True) as p:
        def cmd(op,**kw):
            print(json.dumps(dict(execute=op,arguments=kw)),file=p.stdin,flush=True)
            while True:
                line=p.stdout.readline()
                if not line:raise IOError('QMP disconnected')
                msg=json.loads(line)
                if 'return' in msg:return msg['return']
                if 'error' in msg:raise RuntimeError(msg)
        try:
            assert 'QMP' in json.loads(p.stdout.readline())
            cmd('qmp_capabilities')
            start=time.monotonic()
            base=usage(p)
            before=None
            svc=None
            cmd('cont')
            while True:
                time.sleep(.04)
                out=cmd('human-monitor-command',**{'command-line':'info registers','cpu-index':0})
                regs=[int(v,16) for v in re.findall(r'\bR\d\d=([0-9a-fA-F]+)',out)]
                if regs[10] and before is None:before=usage(p)
                if regs[10]>=2 and svc is None:svc=usage(p)
                if regs[10]>=3:break
                if time.monotonic()-start>30 or (regs[15]<0x80000 and regs[7]==0):
                    raise ValueError(out[:430])
            total=usage(p)
            assert regs[0]==0x60000 and regs[7]==0x1000000 and regs[10]==3 and regs[8]==0x80000,out[:430]
            print(exe.parent.name,'pass',hex(regs[0]),'EL1' if el1 else 'reset EL',
                  'process s (approx)',round(before-base,3),'remap',round(svc-before,3),'cache ops',
                  round(total-svc,3),'conditional SVC')
        finally:
            if p.poll() is None:
                try: cmd('quit');p.wait(timeout=5)
                finally:
                    if p.poll() is None:p.kill()
if __name__=='__main__':
    for folder in sys.argv[1:]:run(Path(folder)/'qemu-system-aarch64.exe')
