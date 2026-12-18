"""Exercise the private stdio client only. No live desktop or SD is used."""
import base64
import json
from pathlib import Path
import subprocess
import sys

def main():
    client=Path(sys.argv[1]).resolve()
    assert client.name.lower()=='pi4control.exe'
    proc=subprocess.Popen([str(client),'lab','mcp'],stdin=subprocess.PIPE,stdout=subprocess.PIPE)
    serial=0
    def rpc(method,**params):
        nonlocal serial
        serial+=1
        proc.stdin.write(json.dumps(dict(jsonrpc='2.0',method=method,params=params,id=serial)).encode()+b'\n')
        proc.stdin.flush()
        data=json.loads(proc.stdout.readline())
        assert data.get('id')==serial and 'result' in data,data
        return data['result']
    def call(name,**kw):
        value=rpc('tools/call',name=name,arguments=kw)
        if value.get('isError'):raise ValueError(value)
        return value['content'][0]['text']
    def obj(tool,**kw):
        return json.loads(call(tool,**kw))
    try:
        hello=rpc('initialize',protocolVersion='2025-06-18',clientInfo=dict(name='Pi4Check',version='1'),capabilities={})
        assert hello['serverInfo']['name']=='riscos-pi4-lab'
        tools=rpc('tools/list')['tools']
        assert any(t['name']=='pi4_lab_stop' for t in tools)
        assert obj('pi4_status')['session']=='lab'
        status=obj('pi4_connect')
        print('Lab:',status['display'],status['control'],'RAM',status['ram_gb'],'HostNet',status['hostnet_sockets'])
        assert status['control']=='ready' and not status['hostnet_sockets']
        answer=obj('riscos_run',command='Pi4Memory')
        assert answer['return_code']==0 and '1979 MiB' in answer['output'],answer
        print(answer['output'].strip())
        content=base64.b64encode(bytes(range(256))).decode()
        call('riscos_write_file',path='TestData',filetype='ffd',base64=True,content=content)
        assert call('riscos_read_file',path='TestData',base64=True)==content
        assert 'TestData,ffd' in obj('riscos_list')
        guest=obj('riscos_run',command='Info HostFS:$.TestData')
        assert guest['return_code']==0 and '256' in guest['output'],guest
        print(guest['output'].strip())
        call('riscos_write_file',path='Names',content='FC000000 ROMStart\nFC010000 ImageHeader\n')
        assert obj('riscos_debug_symbols',action='load',path='Names')['count']==2
        assert obj('riscos_debug_symbols',action='lookup',address='fc00000c')['offset']==12
        listing=obj('riscos_debug_disassemble',address='@ROMStart',count=2)
        assert 'ROMStart+4' in listing['lines'][1],listing
        print(listing['lines'][1])
        assert obj('riscos_debug_read_memory',address='@ImageHeader',length=4)['data'].lower()=='4f53496d'
        assert obj('pi4_status')['running']
        print(call('pi4_lab_stop'))
        assert not obj('pi4_status')['running']
    finally:
        proc.stdin.close()
        assert proc.wait(timeout=15)==0
if __name__=='__main__':main()
