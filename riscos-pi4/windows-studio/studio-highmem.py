"""Paused, diskless 8 GB board check. Requires Studio Windows build."""
import json, os, subprocess,sys,tempfile
from pathlib import Path
exe = Path(sys.argv[1]) / 'qemu-system-aarch64.exe'
args = [str(exe),'-M','raspi4b-4k-8g,memory-backend=pi4ram',
        '-object','memory-backend-ram,id=pi4ram,size=8G,reserve=off,share=off',
        '-cpu','cortex-a72,aarch64=off,x-tcg-fixed-pc=on','-accel','tcg,thread=single',
        '-net','none','-serial','null','-global','bcm2835-vchiq.audiodev=snd0',
        '-audiodev','none,id=snd0','-display','none','-S','-qmp','stdio']
words={0x200000:0xddbac001,0x100200000:0x55749abc,0x1fffffffc:0x189075ab}
for addr,word in words.items():
    args+=['-device',f'loader,addr={addr:#x},data={word:#x},data-len=4']
folder=Path(tempfile.mkdtemp(prefix='ram-',dir=Path.cwd()))
env=dict(os.environ,TEMP=str(folder),TMP=str(folder),RISCOS_PI4_TEMP_RAM='1')
with subprocess.Popen(args,env=env,stdin=-1,stdout=-1,stderr=-1,text=True,creationflags=0x08000000) as p:
    def cmd(op,**kw):
        print(json.dumps(dict(execute=op,arguments=kw)),file=p.stdin,flush=True)
        while True:
            line=p.stdout.readline()
            if not line:raise RuntimeError('QMP stopped')
            msg=json.loads(line)
            if 'return' in msg:return msg['return']
            if 'error' in msg:raise RuntimeError(msg)
    try:
        assert 'QMP' in json.loads(p.stdout.readline())
        cmd('qmp_capabilities')
        info=cmd('query-memory-size-summary')
        print('RAM',info, 'Temp files',[f.stat().st_size for f in folder.iterdir()])
        assert info['base-memory']==8<<30
        for addr,expected in {**words,0x100300000:0}.items():
            line=cmd('human-monitor-command',**{'command-line':f'xp /1wx {addr:#x}'}).strip()
            print(line)
            assert int(line.split()[-1],16)==expected
        cmd('quit')
        assert p.wait(5)==0
    finally:
        if p.poll() is None:
            p.terminate()
            p.wait(5)
        print(p.stderr.read()[:500])
folder.rmdir()
print('No residue')
