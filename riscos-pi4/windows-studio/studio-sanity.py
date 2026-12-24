"""One AArch32 payload on two QEMU builds. Requires no SD, desktop or ROM."""
import json,subprocess as sp,struct,time,sys,hashlib,re
from pathlib import Path
def payload():
    # r8 buffers at 1 MiB, r9 results at 2 MiB. Save CPSR and regs after
    # each group, with all P/U addressing modes and transfers on page edges.
    # Skip the undefined-instruction return at VBAR+4 on normal entry.
    out=[0xea000000,0xe1b0f00e,0xe3a08601,0xe3a09602]
    for i in range(8):out.append(0xe3a00000|(i<<12)|(9+19*i))
    for mode in range(4):
        for edge in (0,4,16,32,60,128):
            out.append(0xe288b000|edge)
            out.append(0xe1a0c00b)
            out.append(0xe82b00ff|(mode<<23)) # STMxx r11!,{r0-r7}
            out.extend(0xe3a00000|(i<<12) for i in range(8))
            out.append(0xe83c00ff|(mode<<23)) # LDMxx r12!,{r0-r7}
            out.append(0xe8a918ff)
            out.append(0xe2800001)
    # A common interpreter lookup loads the base register too. Exercise
    # both intra-page and page-crossing LDM without writeback.
    for mode in range(4):
        for edge in (0,4,12,16,20,32,128):
            out.append(0xe2881000|edge)
            out.append(0xe8110093|(mode<<23)) # LDMxx r1,{r0,r1,r4,r7}
            out.append(0xe8a90093)
    # Save & restore with an indirect branch through PC in the load list.
    out.extend([0xe288d080,0xe28fe008,0xe92d40ff,0xe8bd80ff,0xe7f000f0,
                0xe8a960ff])
    for cond in range(14):
        for op in (0,1,2,3,4,5,6,7,12,13,14,15):
            out.append(0xe3500040 if op%2 else 0xe1520000)
            rn=0 if op in (13,15) else (op&7)
            rd=(op+cond)&7
            word=(cond<<28)|(op<<21)|(rd<<12)|(rn<<16)
            out.extend([word|0x02000481,word|0x63,word|0x401,0xe10fa000,0xe8a904ff])
    # Carry, no-borrow and signed overflow are independent. Save both
    # results and CPSR for register and rotated-immediate operations.
    cv_words=0
    for x in (0,1,127,0x7fffffff,0x80000000,0xfffffffe,0xffffffff):
        out.extend([0xe59f0000,0xea000000,x])
        for y in (0,1,128,0x7fffffff,0x80000000,0x80000001,0xffffffff):
            out.extend([0xe59f1000,0xea000000,y])
            out.extend([0xe0902001,0xe10f3000,0xe0504001,0xe10f5000,0xe8a9003c])
            cv_words+=4
        for imm in (0,1,128,255,0x102):
            out.extend([0xe2902000|imm,0xe10f3000,0xe2504000|imm,0xe10f5000,0xe8a9003c])
            cv_words+=4
    # Interrupt-mask changes, saved mode restore, then flag-only MSR.
    out.extend([0xe10f6000, 0xf10c0080, 0xe10f7000, 0xe4897004,
                0xf1080080, 0xe10f7000, 0xe4897004, 0xe121f006,
                0xe10f7000, 0xe4897004])
    cv_words+=3
    for x in (0,0xf8000000,0x58000000,0xa0000000,0x18000000):
        out.extend([0xe59f0000,0xea000000,x,0xe128f000,0xe10f7000,0xe4897004])
        cv_words+=1
    out.append(0xe128f006)
    # Enable CP10/11. Call one VADD.F32 s8,s8,s0 via BLX three times
    # with FPSCR values 0, 0x310000, 0 (length two, stride two). Save
    # FPSCR and s8..s10 for each run. Point VBAR at the test image for
    # this section only. Cortex-A72 traps the vector VADD, leaving s8
    # unchanged. The scalar instruction must still work on both sides.
    out.extend([
        0xee1c2f10, 0xe3a00702, 0xee0c0f10, 0xf57ff06f,
        0xee116f50, 0xe386060f, 0xee010f50, 0xf57ff06f,
        0xeef87a10, 0xe3a00101, 0xeee80a10, 0xeef15a10,
        0xe28f4060, 0xe3a01000, 0xeb000008, 0xe3a01831,
        0xeb000006, 0xe3a01000, 0xeb000004, 0xeee15a10,
        0xeee87a10, 0xee016f50, 0xf57ff06f, 0xea00000f,
        0xe1a0300e, 0xe3a00000, 0xeee10a10, 0xee040a10,
        0xee040a90, 0xee050a10, 0xe3a005fe, 0xee000a10,
        0xeee11a10, 0xe12fff34, 0xeef10a10, 0xe4890004,
        0xeca94a03, 0xe12fff13, 0xee344a00, 0xe12fff1e,
        0xee0c2f10, 0xf57ff06f,
    ])
    cv_words += 12
    # Same virtual address in both instruction sets. The first word is
    # ADD r4,r0,#(0x70 ROR 14) in ARM, but starts with BX LR in Thumb.
    # Prime an ARM translation before every interworking exit, including
    # a cross-page BLX immediate. A stale ARM hit changes r4 in Thumb.
    out.extend([0xe3a08603, 0xe3a00000, 0xe59f1000, 0xea000000, 0xe2804770,
                0xe59f2000, 0xea000000, 0xe12fff1e, 0xe5881000, 0xe5882004,
                0xe2883001])
    for direct in (False, True):
        out.extend([0xe3a04000, 0xe12fff38, 0xe4894004, 0xe3a04000])
        diff = 0x300000 - (0x80000 + 4 * len(out) + 8)
        out.extend([0xfa000000 | (diff >> 2) if direct else 0xe12fff33,
                    0xe4894004])
    cv_words += 4
    # Add 0x104 so the functions hash to the same primary jump-cache slot.
    # Exercise alternate hits, then invalidate both a hot and a displaced TB.
    # Translate two little functions on the same RAM page. Interleave
    # data stores with changes to code before and after the second
    # translation. Re-enter each function to detect stale code.
    out.extend([0xe3a08603,0xe59f1000,0xea000000,0xe3a05001,
                0xe59f2000,0xea000000,0xe12fff1e,
                0xe5881000,0xe5882004,0xe2883f41,0xe5831000,0xe5832004,
                0xe12fff38,0xe4895004,0xe5880060,
                0xe12fff33,0xe4895004,0xe5880064,
                0xe12fff38,0xe12fff33,0xe12fff38,0xe12fff33,
                0xe2811001,0xe5831000,0xe12fff33,0xe4895004,
                0xe2811001,0xe5c81000,0xe12fff38,0xe4895004])
    # Store a function into a data slot beside live code. Repeat the
    # word, call it, then change the word and call again. A cached data
    # miss must not survive translation of that slot into executable code.
    # r1 is MOV r5,#3, r2 is BX lr, r8 points at the original function.
    out.extend([0xe2883010,0xe5832004,0xe5831000,0xe5831000,
                0xe12fff33,0xe4895004,0xe2811001,0xe5831000,
                0xe12fff33,0xe4895004])
    # Change adjacent data with narrow stores. Then patch the live MOV
    # in the same 32-byte group with a byte and a halfword respectively.
    out.extend([0xe3a00000,0xe5880008,0xe5c81008,0xe1c810ba,
                0xe5987008,0xe4897004,
                0xe2811001,0xe5c81010,0xe12fff33,0xe4895004,
                0xe2811001,0xe1c811b0,0xe12fff33,0xe4895004])
    # Populate both halves of one code line. Translate the upper data
    # slot as a function and patch it while the lower data stays hot.
    out.extend([0xe2883020,0xe2811001,0xe5832004,0xe5831000,
                0xe5880008,0xe5831000,0xe12fff33,0xe4895004,
                0xe5880008,0xe5830008,0xe2811001,0xe5c31000,
                0xe12fff33,0xe4895004])
    cv_words += 7
    # Tight mixed loop. r10 counts trips. Exercise the hit path and a
    # return through LR in the same block as an 8-register stack read.
    out.extend([0xe3a0a000,0xe28aa001,0xe31a0001,0x12844001,0x02855002,
                0xeb000000,0xeafffff9,0xe92d40ff,0xe8bd80ff])
    return struct.pack('<%dI'%len(out),*out),(24*10+4*7*4+10+14*12*9+cv_words+4)*4
def run(folder,exe,fixed,count):
    cpu='cortex-a72,aarch64=off'+(',x-tcg-fixed-pc=on' if fixed else '')
    args=[str(exe),'-M','raspi4b-4k','-cpu',cpu,'-bios','loop.bin','-display','none',
          '-audio','none','-net','none','-serial','null','-S','-qmp','stdio',
          '-accel','tcg,thread=single','-device','loader,file=park.bin,addr=0x90000,force-raw=on',
          '-device','loader,addr=0x80000,cpu-num=0']
    for i in [1,2,3]:args.extend(['-device',f'loader,addr=0x90000,cpu-num={i}'])
    with sp.Popen(args,cwd=folder,stdin=-1,stdout=-1,creationflags=getattr(sp,'CREATE_NO_WINDOW',0)) as p:
        def cmd(name,**kw):
            p.stdin.write(json.dumps({'execute':name,'arguments':kw}).encode()+b'\n')
            p.stdin.flush()
            while True:
                j=json.loads(p.stdout.readline())
                if 'return'in j:return j['return']
                if 'error'in j:raise ValueError(j)
        def regs():
            r=cmd('human-monitor-command',**{'command-line':'info registers','cpu-index':0})
            return [int(v,16) for v in re.findall(r'\bR\d\d=([0-9A-Fa-f]+)',r)]
        try:
            assert 'QMP' in json.loads(p.stdout.readline())
            cmd('qmp_capabilities')
            cmd('cont')
            time.sleep(.5)
            cmd('stop')
            r=regs()
            assert r[9]==0x200000+count and r[10]>100,r
            t=time.perf_counter()
            cmd('cont')
            time.sleep(1.25)
            cmd('stop')
            dt=time.perf_counter()-t
            r2=regs()
            name='fixed.bin' if fixed else 'control.bin'
            cmd('pmemsave',val=0x200000,size=count,filename=name)
            data=(folder/name).read_bytes()
            print(exe.parent.name,'bytes',len(data),'sha256',hashlib.sha256(data).hexdigest()[:16],
                  'mixed million trips/s',round((r2[10]-r[10])/dt/1e6,2))
            assert len(data)==count
            scalar = (0, 0x3f800000, 0, 0)
            assert struct.unpack('<12I', data[-108:-60]) == (
                scalar + (0x310000, 0, 0, 0) + scalar)
            assert struct.unpack('<4I', data[-60:-44]) == (0x1c00000, 0) * 2
            assert struct.unpack('<11I', data[-44:]) == (
                1, 1, 2, 3, 3, 4, 0x50040004, 5, 6, 7, 8)
            return data
        finally:
            if p.poll() is None:
                try:cmd('quit');p.wait(timeout=5)
                finally:
                    if p.poll() is None:p.kill()
def main():
        folder=Path.cwd()/('arm-sanity-'+str(time.time_ns()))
        folder.mkdir()
        program,count=payload()
        (folder/'loop.bin').write_bytes(program)
        (folder/'park.bin').write_bytes(struct.pack('<II',0xe320f003,0xeafffffd))
        control,fast=[run(folder,Path(exe).resolve(),i,count) for i,exe in enumerate(sys.argv[1:])]
        assert control==fast,next(i for i in range(count) if control[i]!=fast[i])
        print('Matched')
if __name__=='__main__':main()
