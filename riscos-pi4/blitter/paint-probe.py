"""Generate a test module for the disposable 1920x1080 32-bit desktop."""
from pathlib import Path
import argparse
import random
import struct
import subprocess
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--llvm", required=True, type=Path, help="LLVM bin directory")
parser.add_argument("destination", type=Path, help="New PaintProbe,ffa file")
args = parser.parse_args()
temp = tempfile.TemporaryDirectory()
out = Path(temp.name)
w,h=129,80
rand=random.Random(44)
src=rand.randbytes(w*h*4)
bg=rand.randbytes(w*h*4)
for i,data in enumerate([bg,src,src,src]):
    mask=b''
    if i==2:mask=rand.randbytes(((w+31)//32)*4*h)
    if i==3:mask=b''.join(bytes([0,1,2,126,127,128,129,253,254,255])+rand.randbytes(122) for _ in range(h))
    size=44+len(data)+len(mask)
    (out/f'probe{i}.bin').write_bytes(struct.pack('<5I12s7I',size+16,1,16,size+16,size,b'test',w-1,h-1,0,31,44,44+(len(data) if mask else 0),0xb01680b5 if i==3 else 0x301680b5)+data+mask)
s=r'''
.syntax unified
.arm
base:
.word 0,0,0,0,title-base,title-base,cmd-base,0,0,0,0,0,flags-base
title: .asciz "PaintProbe"
.balign 4
flags: .word 1
cmd: .asciz "PaintCheck"
.balign 4
.word check-base,0,title-base,title-base
.asciz "PaintTime"
.balign 4
.word bench-base,0,title-base,title-base
.word 0
font: .asciz "Homerton.Medium"
sample: .asciz "RISC OS 5.31  The quick brown fox jumps over the lazy dog. AaBb 0123456789"
.balign 4
check: mov r0,#0
b run
bench: mov r0,#1
run:
push {r1-r12,lr}
mov r11,r0
mov r0,#26
swi 0x20000
adr r10,base
'''
cases=[(2,8),(3,8),(1,0x8000),(3,0x5b08),(2,0x4108),(2,0),(3,0),(2,24),(3,24),(1,0x0100),(1,0xff00),(3,8),(2,8)]
def plot(i,action,x,y):
    return f'''
mov r0,#564
ldr r1,=area{i}-base
add r1,r1,r10
add r2,r1,#16
ldr r3,={2*x}
ldr r4,={2*y}
ldr r5,={action}
mov r6,#0
mov r7,#0
swi 0x2002e
bvs error
'''
for k,(i,a) in enumerate(cases):
    x,y=(160+142*k,300) if k<11 else (-9,300+(k-11)*96)
    s+=plot(0,0,x,y)
    if k<3:
        s+=f'''swi 0x20042
mov r9,r0
cmp r11,#0
moveq r8,#1
movne r8,#400
loop{k}:
'''+plot(i,a,x,y)+f'''subs r8,r8,#1
bne loop{k}
bl report
'''
    else:s+=plot(i,a,x,y)
s+='''
b find
.ltorg
find:
add r1,r10,#(font-base)
mov r2,#256
mov r3,#256
mov r4,#0
mov r5,#0
swi 0x60081
bvs error
mov r8,r0
swi 0x20042
mov r9,r0
cmp r11,#0
moveq r6,#1
movne r6,#1500
paint:
mov r0,r8
add r1,r10,#(sample-base)
mov r2,#0x110
mov r3,#400
mov r4,#1000
swi 0x60086
bvs error
subs r6,r6,#1
bne paint
bl report
mov r0,r8
swi 0x60082
bvs error
cmp r11,#0
bne error
adr r0,vars
sub sp,sp,#16
mov r1,sp
swi 0x20031
ldr r7,[sp]
ldr r6,[sp,#4]
add sp,sp,#16
mov r4,#512
mov r5,#88
mov r2,#200
mov r3,#1200
bl hash
mov r4,#700
mov r5,#80
mov r2,#0
mov r3,#1728
bl hash
mov r4,#604
mov r5,#80
mov r2,#0
mov r3,#120
bl hash
@ Exercise flag-setting register shifts, including high counts and both
@ initial carries. Include conditional register shifts with Rd == Rm.
mov r6,#0
mov r8,#0
ldr r1,=0x98765431
ldr r2,=0xf7110000
shiftloop:
and r3,r6,#1
mov r4,r6,lsr #1
cmp r3,#1
movs r0,r1,lsr r4
adc r8,r0,r8,ror #3
moveq r0,r0,lsr r4
orrne r0,r2,r0,lsr r4
eor r8,r0,r8,ror #13
add r6,r6,#1
cmp r6,#1024
bne shiftloop
mov r0,r8
bl hex
cmp r0,r0
error:
pop {r1-r12,pc}
vars: .word 149,6,-1
hash:
mla r4,r6,r4,r7
add r4,r4,r2,lsl #2
mov r0,#0
row:
mov r1,r3
pixel:
subs r1,r1,#1
ldr r8,[r4,r1,lsl #2]
add r0,r8,r0,ror #7
bne pixel
add r4,r4,r6
subs r5,r5,#1
bne row
b hex
report:
push {r0-r4,lr}
swi 0x20042
sub r0,r0,r9
b print
hex:
push {r0-r4,lr}
print:
sub sp,sp,#16
mov r1,sp
mov r2,#12
swi 0x200d4
swi 0x20002
swi 0x20120
add sp,sp,#16
pop {r0-r4,pc}
.ltorg
'''
for i in range(4):s+=f'area{i}: .incbin "probe{i}.bin"\n'
(out/'render-probe.s').write_text(s)

# Link local calls at zero. All module addresses are PC or base relative.
subprocess.run([args.llvm / "clang", "--target=arm-none-eabi", "-mcpu=cortex-a72",
                "-mfloat-abi=soft", "-c", "render-probe.s", "-o", "probe.o"],
               cwd=out, check=True)
subprocess.run([args.llvm / "ld.lld", "-Ttext=0", "--oformat=binary",
                "-o", "module", "probe.o"], cwd=out, check=True)
with args.destination.open("xb") as dest:
    dest.write((out / "module").read_bytes())
temp.cleanup()
