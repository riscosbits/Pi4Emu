"""Generate a secondary Ninja file from an existing Meson MinGW build.
Run in the build directory. Original build.ninja is left untouched."""
from pathlib import Path
import re,sys
stage=sys.argv[1]
assert stage in ['train','release','plain','lto']
# Use the generated MinGW Ninja graph. Generated code, libraries and
# compiler settings for unrelated devices stay as configured by Meson.
src=Path('build.ninja').read_text(encoding='utf8').splitlines()
p=Path('pi-studio3-profile').resolve()
p.mkdir(exist_ok=True)
profiles={f.name for f in p.rglob('*.gcda')}
if stage=='train' and profiles:
    raise SystemExit('Use an empty pi-studio3-profile directory for fresh training.')
if stage in ('release','lto') and len(profiles) < 45:
    raise SystemExit('Train the emulator before generating the release build.')
def group(f):
    if f.startswith(('target/arm/tcg/translate-a64','target/arm/tcg/translate-s','target/arm/tcg/translate-m',
                     'target/arm/tcg/sve','target/arm/tcg/sme','target/arm/tcg/vec_helper','target/arm/tcg/mve',
                     'target/arm/tcg/gengvec64','target/arm/tcg/fp8','target/arm/tcg/m_helper')):
        return ''
    if f in ('cpu-common.c','cpu-target.c','accel/accel-system.c') or f.startswith(
            ('target/arm/', 'accel/tcg/', 'tcg/')):
        return 'engine'
    if f.startswith(('hw/arm/bcm','hw/arm/raspi','hw/misc/bcm','hw/display/bcm','hw/sd/',
                     'hw/misc/riscos','hw/misc/vmchannel','hw/misc/hostnet','hw/intc/arm_gic',
                     'hw/intc/bcm','hw/timer/bcm','hw/core/cpu','hw/core/irq','hw/input/hid',
                     'hw/usb/hcd-dwc2','hw/usb/core.c','hw/usb/dev-hid','hw/usb/dev-hub',
                     'system/physmem','system/memory','system/ioport','system/cpus','system/dma',
                     'system/qdev','system/dirty','system/ram','ui/input','ui/console','ui/dx11',
                     'block/qcow2','block/io.c','block/file-win32.c','block/block-backend.c',
                     'util/qemu-timer','util/main-loop','util/async','util/aio-win32','util/thread',
                     'util/qht','util/coroutine','util/iov','util/buffer','util/event_notifier',
                     'util/qemu-thread','util/qemu-lock','util/qemu-coroutine',
                     'util/qemu-timer','util/qemu-error','util/qemu-main','util/oslib-win32',
                     'util/bitmap','util/bitops','util/rcu','util/atomic','util/qsp',
                     'util/notify','util/aio','util/poll','util/async','util/lockcnt',
                     'util/hbitmap','util/cache','util/host-utils','util/bufferiszero',
                     'system/cpu-timers','system/runstate','system/qtest','system/memory',
                     'system/rtc','system/cpu-throttle','system/watchpoint','system/vl.c',
                     'system/dirty','system/replay','system/device_tree','system/device',
                     'block.c','block/blkio','block/dirty-bitmap','block/snapshot',
                     'block/raw-format','block/throttle','block/write-threshold',
                     'hw/usb/bus.c','hw/usb/desc','hw/usb/dev-network','hw/usb/libhw',
                     'hw/core/clock','hw/core/qdev','hw/core/sysbus','hw/core/bus',
                     'hw/core/reset','hw/core/machine','hw/core/or-irq','hw/core/split-irq',
                     'hw/core/gpio','hw/core/loader','hw/core/ptimer','hw/char/pl011',
                     'hw/char/bcm','audio/dsound','audio/audio.c','audio/mixeng',
                     'ui/win32-kbd','ui/keymaps','ui/cursor','ui/qemu-pixman',
                     'qom/object','qom/container','replay/replay','plugins/core')):
        return 'system'
    return ''
# The Windows x64 baseline, stack protection and register clearing are
# inherited from Meson. Keep the instruction set portable.
gen='-fprofile-generate='+p.as_posix()
use='-fprofile-use='+p.as_posix()
files=[]
lto='-flto=2'
mode=''
prefix = '' if Path('../target/arm/cpu.c').is_file() else r'[^/ ]+/'
source_rule = re.compile(r'build (.*?\.obj): (?:c|cpp)_COMPILER(?:_RSP)? \.\./'
                         + prefix + r'(.*?\.c(?:pp)?) ')
for i,line in enumerate(src):
    if line.startswith('build '):
        mode=''
        file=''
        m=source_rule.match(line)
        if m:
            obj,file=m.groups()
            mode=group(file)
        if line.startswith('build qemu-system-aarch64.exe:'):
            mode='link'
    if mode=='link' and line.startswith(' LINK_ARGS = '):
        src[i]+={'train':' "'+gen+'"','lto':' -O3 '+lto,'release':'','plain':''}[stage]
    if mode in ('engine','system') and line.startswith(' ARGS = '):
        flags=['-O3']
        # Avoid training overhead in the per-branch helper. Do not collect
        # profiles for the graphical front end during headless training.
        # MinGW __try1 in qemu_close_socket_osfhandle uses fixed labels.
        # Profile-driven duplication of that block can fail assembly.
        collect=file not in ('target/arm/tcg/hflags.c', 'util/oslib-win32.c')
        collect=collect and not file.startswith('ui/dx11')
        if stage=='train' and collect:flags.extend([gen,'-fprofile-update=atomic'])
        if stage in ('release','lto') and collect:
            # Handle objects excluded from the final executable.
            if obj.replace('/','#').removesuffix('.obj')+'.gcda' in profiles:
                flags.extend([use,'-fprofile-correction','-fprofile-partial-training'])
            elif mode=='engine' and 'stubs' not in obj and 'libuser' not in obj:
                print('Unprofiled engine object:',obj)
        # Optimise across device and address-space boundaries as well as
        # across the translator. Keep coroutines, front ends and C++ out.
        if stage=='lto' and (mode=='engine' or file.startswith((
            'hw/intc/arm_gic','hw/core/irq','hw/core/cpu','hw/sd/',
            'hw/arm/bcm','hw/misc/bcm','hw/display/bcm','hw/usb/hcd-dwc2',
            'hw/misc/riscos','hw/misc/vmchannel','hw/misc/hostnet',
            'system/physmem','system/memory','system/cpus','system/dma',
            'system/dirty','system/ram','util/qemu-timer','util/qht',
            'system/cpu-timers','hw/usb/core.c','hw/usb/dev-hid','hw/input/hid',
            'hw/core/or-irq','hw/core/split-irq','hw/intc/bcm','hw/timer/bcm',
            'util/qemu-thread','util/qemu-lock','util/bitmap','util/bitops',
            'util/rcu','util/qsp','util/main-loop','util/async','util/aio-win32'))):
            flags.append(lto)
        src[i]=line+' '+' '.join('"'+v+'"' for v in flags)
        files.append((mode,file))
assert len(files)>45,files[:5]
print(stage,len(files),'objects,',sum(a=='engine' for a,b in files),'in CPU and translator')
Path('pi-studio-'+stage+'.ninja').write_bytes(('\n'.join(src)+'\n').encode('utf8'))
