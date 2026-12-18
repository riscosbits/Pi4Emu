"""Replay a Pi 4 guest's captured 2D screen-transfer geometries on real DMA.
No ROM, SD, HostFS or desktop. The framebuffer is deterministic random data.
Python models the pre-optimisation row snapshot, including vertical overlap.
"""
from pathlib import Path
from base64 import b64decode
import sys,struct,tempfile,random,hashlib,subprocess,time,statistics
def read_transfers(file):
    transfers=[]
    for line in Path(file).read_text().splitlines():
        if not line.startswith('bcm2835_dma_2d '):continue
        row=line.split()
        op=[int(row[i],0) for i in [4,6,8,10,13,15]]
        transfers.append(op)
    assert transfers
    return transfers
RAM=0x3c000000
BUS=0xfc000000
CB=0x20000
CHANNEL=0xfe007200
def control_blocks(transfers):
    out=bytearray()
    for i,(src,dst,width,rows,ss,ds) in enumerate(transfers):
        next_cb=0xc0000000+CB+(i+1)*32 if i+1<len(transfers) else 0
        out.extend(struct.pack('<4Ihh3I',0x332,src,dst,((rows-1)<<16)|width,ss,ds,next_cb,0,0))
    return out
def reference(seed,transfers):
    fb=bytearray(seed)
    for src,dst,width,rows,ss,ds in transfers:
        for y in range(rows):
            s,d=src-BUS,dst-BUS
            assert 0<=s<=len(fb)-width and 0<=d<=len(fb)-width
            fb[d:d+width]=fb[s:s+width]
            src+=width+ss
            dst+=width+ds
    return fb
def exercise(exe,d,transfers,expected):
    cmd=[str(Path(exe).resolve()),'-M','raspi4b-4k','-cpu','cortex-a72,aarch64=off,x-tcg-fixed-pc=on',
        '-accel','tcg,thread=single','-S','-display','none','-monitor','none','-serial','null',
        '-net','none','-audiodev','none,id=snd0','-global','bcm2835-vchiq.audiodev=snd0',
        '-device',f'loader,file=frame.bin,addr={RAM},force-raw=on',
        '-device',f'loader,file=rects.bin,addr={CB},force-raw=on',
        '-qtest','stdio','-qtest-log','NUL']
    with subprocess.Popen(cmd,cwd=d,stdin=-1,stdout=-1,creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0)) as p:
        def ask(s):
            p.stdin.write(s.encode()+b'\n')
            p.stdin.flush()
            while True:
                reply=p.stdout.readline()
                if not reply:raise RuntimeError('qtest ended')
                if reply.startswith(b'IRQ '):continue
                if not reply.startswith(b'OK'):raise RuntimeError(reply[:130])
                return reply[2:].strip()
        def read(reg):return int(ask(f'readl {CHANNEL+reg}'),0)
        def write(reg,n):ask(f'writel {CHANNEL+reg} {n}')
        def replay():
            write(4,0xc0000000+CB)
            start=time.perf_counter_ns()
            write(0,1)
            ms=(time.perf_counter_ns()-start)/1e6
            assert read(0)&2 and read(4)==0 and read(20)==0
            src,dst,width,rows,ss,ds=transfers[-1]
            assert read(12)==(src+(rows-1)*(width+ss)+width)&0xffffffff
            assert read(16)==(dst+(rows-1)*(width+ds)+width)&0xffffffff
            return ms
        try:
            assert int(ask(f'readl {CB}'),0)==0x332
            replay()
            got=bytearray()
            while len(got)<len(expected):
                n=min(262144,len(expected)-len(got))
                block=b64decode(ask(f'b64read {RAM+len(got)} {n}'))
                assert len(block)==n
                got+=block
            assert got==expected,next((i,x,y) for i,(x,y) in enumerate(zip(got,expected)) if x!=y)
            # A handful of very short host-side timings, excluding I/O and boot.
            times=[round(replay(),2) for i in range(5)]
            print(Path(exe).parent.name,'matched',len(got),'bytes',hashlib.sha256(got).hexdigest()[:16],
                  'ms',times,'median',statistics.median(times),flush=True)
        finally:
            # The paused qtest child has no drives or writable user data.
            p.stdin.close()
            try:p.wait(timeout=1)
            except subprocess.TimeoutExpired:p.terminate();p.wait(timeout=8)
if __name__=='__main__':
    seed=random.Random(20261218).randbytes(12*1024*1024)
    ops=read_transfers(sys.argv[1])
    print(len(ops),'rectangles',sum(op[3] for op in ops),'rows',sum(op[2]*op[3] for op in ops),'bytes')
    test=BUS+0xa00000
    # Horizontal overlap both directions, unequal strides, tiny copies,
    # a backwards move, repeated source rows and non-word-aligned pitch.
    ops.extend([[test,test+17,451,10,65,65],[test+18,test,453,17,65,65],
        [test,test+20000,33,120,701,1789],[test,test+200,17,2,0,0],
        [test+80000,test+88000,311,24,-2311,-2311],[test,test+3100,20,10,-20,-20],
        [test+60000,test+62000,48,13,-97,-97]])
    expected=reference(seed,ops)
    with tempfile.TemporaryDirectory(prefix='dma-replay-',dir=Path.cwd()) as tmp:
        d=Path(tmp)
        (d/'frame.bin').write_bytes(seed)
        (d/'rects.bin').write_bytes(control_blocks(ops))
        for exe in sys.argv[2:]:exercise(exe,d,ops,expected)
