#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Start a private RISC OS 5.31 desktop on Linux x86-64."""
import argparse
import fcntl
import ipaddress
import json
import os
from pathlib import Path
import sys
import shutil
import tempfile

import pi4_rom

HERE = Path(__file__).resolve().parent
MODES = ('auto','640x480','800x600','1024x768','1152x720','1280x720','1280x800',
         '1280x1024','1440x900','1600x1200','1920x1080','1920x1200')
CHOICES = dict(usb=('on','off'), boot=('sdfs','hostfs'), ram=('2','4'), mode=MODES, backing=('auto','ram','file'), network=('off','on'), sound=('auto','off','on'),
               renderer=('direct','sdl','centre'), bridge=('on','off'), colours=('auto','531','native'),
               refresh=('60','30'), dns=('auto','sd','manual'))
DEFAULT = {name:values[0] for name,values in CHOICES.items()}
DEFAULT['rom'] = 'RISCOS.IMG'
DEFAULT['dns_address'] = ''


def dns_server(cfg, resolv=Path('/etc/resolv.conf')):
    """Map only the factory resolver. HostNet opens sockets on the host."""
    if cfg['network'] != 'on' or cfg.get('dns','auto') == 'sd':
        return None
    manual = cfg.get('dns') == 'manual'
    if manual:
        servers = [cfg.get('dns_address','')]
    else:
        try:
            lines = resolv.read_text(errors='replace').splitlines()
        except OSError:
            return None
        servers = [p[1] for line in lines if len(p := line.split()) >= 2 and p[0] == 'nameserver']
    for server in servers:
        try:
            ip = ipaddress.IPv4Address(server)
        except ValueError:
            continue
        if 0 < int(ip) < 0xe0000000:
            return str(ip)
    if manual:
        raise ValueError('Enter a unicast IPv4 DNS server address.')
    return None


def load(path):
    data = json.loads(path.read_text()) if path.exists() else {}
    if not isinstance(data,dict) or not data.keys() <= DEFAULT.keys():
        raise ValueError(f'Invalid settings file {path}')
    result = {**DEFAULT, **data}
    for name, values in CHOICES.items():
        if result[name] not in values:
            raise ValueError(f'Invalid {name} in {path}')
    if not isinstance(result['rom'], str):
        raise ValueError('Invalid ROM path')
    if not isinstance(result['dns_address'], str):
        raise ValueError('Invalid DNS address')
    return result


def save(path, settings):
    # Copy the verified image rather than retaining a movable download.
    settings = dict(settings, rom=pi4_rom.store(path.parent.resolve(), settings['rom']))
    with tempfile.NamedTemporaryFile(mode='w', dir=path.parent, delete=False) as tmp:
        json.dump(settings, tmp, indent=2)
        tmp.write('\n')
        tmp.flush()
        os.fsync(tmp.fileno())
    os.replace(tmp.name, path)
    return settings


def layer(boot):
    return {'sdfs':'sd.qcow2', 'hostfs':'hostfs.qcow2'}[boot]


def check(root, cfg):
    if cfg.get('dns') == 'manual':
        dns_server(cfg)
    if not root.is_dir() or root.stat().st_uid != os.getuid() or root.stat().st_mode & 0o077:
        raise ValueError('Use a private instance directory owned by you (mode 700)')
    if ',' in str(root):
        raise ValueError('Choose an instance path without commas')
    share = root/'HostFS'
    if not share.exists() and not share.is_symlink():
        share.mkdir(mode=0o700, exist_ok=True)
    if not share.is_dir() or share.is_symlink():
        raise ValueError('Expected a private HostFS directory')
    if cfg['boot'] == 'hostfs':
        if not (share/'!Boot/Resources/Pi4Boot/Pi4Start,feb').is_file():
            raise ValueError('Start SDFS and run SetupHost before selecting HostFS boot. See README.md.')
        if pi4_rom.sha(pi4_rom.read_image(root/cfg['rom'])) != pi4_rom.ROM531:
            raise ValueError('HostFS boot needs the bundled RISC OS 5.31 ROM.')
    for file in (cfg['rom'],'cmos.bin',layer(cfg['boot']),'card.img'):
        if not (root/file).is_file():
            raise ValueError(f'Missing {file}')
    if (root/'card.img').stat().st_size != 2**31:
        raise ValueError('Expected a 2 GiB base image')


def acquire(root):
    # Also detect a running older preview which predates .pi4.lock.
    lock = (root/'.pi4.lock').open('a+')
    try:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        with (root/'sd.qcow2').open('r+b') as layer:
            fcntl.lockf(layer, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        lock.close()
        raise ValueError('This SD layer is in use. Shut down the running guest first.') from None
    except OSError:
        lock.close()
        raise
    os.set_inheritable(lock.fileno(), True)
    return lock


def command(root, settings):
    engine = os.environ.get('PI4_ENGINE', str(HERE/'qemu-system-aarch64'))
    root = root.resolve()
    rom, cmos, key, address = pi4_rom.pair(root, settings['rom'], Path(engine).resolve())
    machine = 'raspi4b-4k' if settings['ram'] == '2' else 'raspi4b-4k-4g'
    display = os.environ.get('PI4_DISPLAY','sdl,gl=off')
    wsl = 'WSL_DISTRO_NAME' in os.environ or Path('/mnt/wslg').is_dir()
    sound = settings['sound']
    audio = 'sdl' if sound == 'on' or (sound == 'auto' and not wsl) else 'none'
    audio = os.environ.get('PI4_AUDIO',audio)
    if audio not in ('sdl','none'):
        raise ValueError('PI4_AUDIO accepts sdl or none')
    env = dict(os.environ, PI4_WSL_TABLET='1', PI4_LINUX_CURSOR='1',
               PI4_SDL_DIRECT='0' if settings['renderer']=='sdl' else '1',
               PI4_SDL_CENTRE='1' if settings['renderer']=='centre' else '0')
    env['SDL_FRAMEBUFFER_ACCELERATION']='0'
    env['SDL_RENDER_DRIVER']='software'
    if wsl:
        env.setdefault('SDL_VIDEODRIVER','x11')
    args = [str(Path(engine).resolve()),'-M',machine,'-cpu',
            'cortex-a72,aarch64=off,x-tcg-fixed-pc=on','-accel','tcg,thread=single',
            '-net','none','-serial','null','-kernel',str(rom.resolve()),
            '-device',f'loader,file={cmos},addr={address:#x},force-raw=on',
            '-drive',f"file={layer(settings['boot'])},if=sd,format=qcow2,backing.driver=raw,"
                     'backing.read-only=on,backing.file.driver=file,backing.file.filename=card.img',
            '-global',f'bcm2838-peripherals.vmchannel-root={root}/HostFS',
            '-global','hostnet.sockets='+settings['network'],
            '-global','bcm2835-vsyncgen.hz='+settings.get('refresh','60'),
            '-global','bcm2835-vchiq.audiodev=snd0',
            '-device','usb-hub,bus=usb-bus.0,port=1,ports=2',
            '-device','usb-kbd,bus=usb-bus.0,port=1.1',
            '-device','usb-tablet,bus=usb-bus.0,port=1.2',
            '-audiodev',audio+',id=snd0','-display',display,'-name','Pi4-Linux','-monitor','none']
    # A directory tells QEMU to create and immediately unlink a temporary
    # file. MAP_SHARED lets Linux reclaim its cold pages without using swap.
    backing = settings.get('backing','auto')
    if backing == 'file' or (backing == 'auto' and wsl and settings['ram'] == '4'):
        size = int(settings['ram'])
        if shutil.disk_usage(root).free < (size + 1)*2**30:
            raise ValueError(f'Allow at least {size+1} GiB free for temporary memory and SD changes.')
        args[args.index('-M')+1] += ',memory-backend=pi4ram'
        args.extend(['-object',f'memory-backend-file,id=pi4ram,size={size}G,mem-path=.,share=on'])
    server = dns_server(settings)
    if server and server != '192.168.1.254':
        args += ['-global','hostnet.dns='+server]
    if settings['mode']!='auto':
        args += ['-global','bcm2835-property.mode='+settings['mode']]
    if settings['colours']=='531' or (settings['colours']=='auto' and key!=pi4_rom.ROM530):
        args += ['-global','bcm2835-fb.reverse-pixel-order=on']
    if settings['bridge']=='on':
        args += ['-global','vmchannel.control=on','-qmp','unix:bridge.sock,server=on,wait=off']
    return args,env


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('instance',type=Path)
    for name, values in CHOICES.items():
        parser.add_argument('--'+name, choices=values)
    parser.add_argument('--rom',type=Path,help='Select a ROM without overwriting the bundled file')
    parser.add_argument('--dns-address',help='IPv4 address for --dns manual')
    parser.add_argument('--save',action='store_true',help='Remember settings in the instance')
    parser.add_argument('--show',action='store_true',help='Print effective settings without starting')
    opts=parser.parse_args()
    root=opts.instance.resolve(strict=True)
    cfgpath=root/'pi4.json'
    cfg=load(cfgpath)
    for name in CHOICES:
        value=getattr(opts,name)
        if value is not None:
            cfg[name]=value
    if opts.rom is not None:
        cfg['rom']=str(opts.rom.resolve(strict=True))
    if opts.dns_address is not None:
        cfg['dns_address']=opts.dns_address.strip()
    check(root,cfg)
    if opts.save:
        cfg=save(cfgpath,cfg)
    if opts.show:
        print(json.dumps(cfg,indent=2))
        return
    os.umask(0o077)
    lock=acquire(root)
    cmd,env=command(root,cfg)
    os.chdir(root)
    if cfg['usb']=='on':
        import pi4_usb
        pi4_usb.prepare(root/'HostFS', cfg['boot']=='hostfs')
        pi4_usb.start(cmd, root, lock, env)
    os.execve(cmd[0],cmd,env)


if __name__=='__main__':
    try:
        main()
    except (ValueError,OSError,RuntimeError) as exc:
        if os.environ.get('PI4_GUI_ERRORS') == '1':
            from settings import Gtk
            alert = Gtk.MessageDialog(message_type=Gtk.MessageType.ERROR,
                        buttons=Gtk.ButtonsType.CLOSE, text='Cannot start Pi4Emu')
            alert.format_secondary_text(str(exc))
            alert.run()
            alert.destroy()
        raise SystemExit(f'Pi4Emu failed: {exc}') from exc
