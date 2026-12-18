"""Build a separate local Windows kit. Never enumerate State or HostFS."""
from pathlib import Path
import hashlib
import re
import runpy
import zipfile
import sys

def build(root,assets):
    q=runpy.run_path('studio-portable.py')
    bundle={}
    def add(name,data):
        if name in bundle:raise ValueError('Duplicate '+name)
        if b'users' in data.lower() and re.search(rb'(?i):[\\/]+users[\\/]+',data):
            raise ValueError('Local user directory in '+name)
        bundle[name]=data
    for f in assets:
        name=f.relative_to(root).as_posix()
        if name.startswith('Pi4-Studio/') or name in {
            'Pi4.exe','Pi4Control.exe','Pi4-Performance.html','Start-Pi4-Studio.cmd','Pi4-Studio-source.zip','Pi4-Studio.patch'}:
            add(name,f.read_bytes())
    for name in ('Pi4-portable.txt','Portable-guide.md','Portable-guide.html'):
        add(name.replace('Portable-guide','Pi4-Studio'),Path(name).read_bytes())
    # Preserve the ROM developer's full accompanying licence and readme.
    for name in ('RISCOS.IMG','cmos.bin','LICENSE','ReadMe.txt'):
        add('Pi4-531/'+name,(root/'Pi4-531'/name).read_bytes())
    assert hashlib.sha256(bundle['Pi4-531/RISCOS.IMG']).hexdigest()=='f0d5a86aa9dddeda95437b4b02c08615c9e13532c4f0a04ae47fba5cde2c3229'
    assert hashlib.sha256(bundle['Pi4-531/cmos.bin']).hexdigest()=='dd7c9859726cec5a61f3cf6c99ea0241a18bf95ed0cff847600b9164ea8abb8c'
    for name,key in [('Pi4-Studio-clean.qcow2','CLEAN'),('Pi4-Studio-lab.qcow2','LAB')]:
        add('Persistent-kit/'+name,q['portable'](root/'Persistent-kit'/name,q[key]))
    add('State/Pi4-531.qcow2',bundle['Persistent-kit/Pi4-Studio-clean.qcow2'])
    assert hashlib.sha256(bundle['State/Pi4-531.qcow2']).hexdigest()=='9c7dbb10ec8b43ed76b4450ce73148c66c2fb82741672c614bfaab3319be6220'
    assert hashlib.sha256(bundle['Persistent-kit/Pi4-Studio-lab.qcow2']).hexdigest() in Path('studio/Lab.cs').read_text()
    add('HostFS-531/',b'')
    assert sum(k.startswith('State/') for k in bundle)==1
    assert not any(n.lower().endswith(('.log','.img.bak','.ppm','card.img','.json','.lnk','.tmp')) for n in bundle)
    manifest=''.join(hashlib.sha256(data).hexdigest()+'  '+name+'\n' for name,data in sorted(bundle.items()) if not name.endswith('/'))
    add('Pi4-Studio-SHA256.txt',manifest.encode())
    for url in re.findall(r'href="([^"]+)"',bundle['Pi4-Studio.html'].decode()):
        if url.startswith(('https://','#')):continue
        assert url in bundle or url+'/' in bundle,url
    dest=root/'Pi4-Studio-Windows-x64.zip'
    if not dest.exists():
        with zipfile.ZipFile(dest,'x',compression=zipfile.ZIP_DEFLATED) as z:
            for name,data in sorted(bundle.items()):z.writestr(name,data)
    with zipfile.ZipFile(dest) as z:
        assert set(z.namelist())==set(bundle)
        for name,contents in bundle.items():
            assert contents==z.read(name),name
    print('Personal Windows kit',len(bundle),'entries,',dest.stat().st_size,'bytes')
    return dest
