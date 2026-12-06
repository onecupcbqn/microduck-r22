"""Exercise the exact BENCH responder with a mocked UART and an independent host decoder."""
import ctypes as c
from pathlib import Path
import subprocess
import sys
import tempfile

root=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root/'host'))
from hostwire import encode, Parser
import struct

with tempfile.TemporaryDirectory() as td:
    lib=Path(td)/'rail.so'
    cmd=['cc','-std=c11','-Wall','-Wextra','-Werror','-shared','-fPIC',
         '-ffunction-sections','-fvisibility=default','-Wl,--gc-sections','-DRAIL_TEST']
    for d in ('include','core','bench'): cmd.extend(['-I',str(root/d)])
    # shutdown_bus.c also supplies the project's CRC32C. Its unrelated functions
    # have no callers; link using hidden visibility for the core compilation only.
    deps=[]
    for f in ('core/link.c','core/shutdown_bus.c'):
        obj=Path(td)/(Path(f).stem+'.o')
        subprocess.run(cmd[:cmd.index('-shared')]+['-fPIC','-fvisibility=hidden','-ffunction-sections','-I',str(root/'include'),'-I',str(root/'core'),'-c',str(root/f),'-o',str(obj)],check=True)
        deps.append(str(obj))
    subprocess.run(cmd+deps+[str(root/'bench/rail_feedback.c'),str(root/'tests/rail_mock.c'),'-o',str(lib)],check=True)
    m=c.CDLL(str(lib))
    m.inject.argtypes=[c.c_ubyte,c.c_uint32]
    m.poll_at.argtypes=[c.c_uint32,c.c_uint32]
    m.sample.argtypes=[c.c_uint32,c.c_int]
    m.expected_end.restype=c.c_uint32
    buf=(c.c_ubyte*256)()
    def emitted(): return bytes(buf[:m.take(buf)])
    def feed(w,start):
        for i,b in enumerate(w):m.inject(b,(start+10*i)&0xffffffff)
        return (start+10*(len(w)-1))&0xffffffff
    req=encode(9,0xf3fa,struct.pack('<BBH',1,0,11000))
    def ask(start,ms,req=req):
        t=feed(req,start)
        m.poll_at((t+299)&0xffffffff,ms)
        assert not emitted()
        m.poll_at((t+300)&0xffffffff,ms)
        res=emitted()
        if not res: return None
        assert m.expected_end()==(t+11000)&0xffffffff
        x,=Parser().feed(res)
        assert (x['src'],x['dst'],x['kind'],x['seq'])==(2,1,10,0xf3fa)
        assert b'\xfa' not in res and b'\xfc' not in res
        m.finish(1)
        return struct.unpack('<BBHIII6H',x['payload'])
    m.rail_feedback_init()
    m.poll_at(14000,14)
    assert not emitted()
    assert ask(15000,16)[:4]==(1,0,0,0)
    m.sample(20,1)
    assert ask(20000,21) is None  # first grant still owned
    assert ask(27000,27)==(1,1,0,1,20,27,1771,1234,321,2048,1364,1500)
    assert ask(60000,60)[1]==0
    m.sample(60,0)
    assert ask(73000,73)[:5]==(1,0,0,1,20)
    m.sample(85,1)
    assert ask(87000,87)[3]==2
    base=100000
    for request in (
        encode(8,2,b'\x01\x00\x01\x00\x00\x00\xb8\x24'),
        encode(6,2,struct.pack('<BBHII',2,0,11000,0,0)),
        encode(9,2,struct.pack('<BBH',1,0,10999)),
        encode(9,2,struct.pack('<BBH',1,1,11000)),
        encode(9,2,b'\x01'),encode(9,2,struct.pack('<BBH',1,0,11000),src=2,dst=1),
        req[:-2]+bytes([req[-2]^1])+req[-1:],
        bytes.fromhex('00 FA AF 0E 01 96 05 00 00 AA ED 00 FC CF 0F 01 00 00 00 00 10 ED')):
        assert ask(base,base//1000,request) is None
        base+=12000
    t=feed(req,base); m.inject(0,(t+110)&0xffffffff);m.poll_at(t+1000,base//1000)
    assert not emitted()
    t=feed(req,base+12000);m.fault();m.poll_at(t+500,300)
    assert not emitted()
    t=feed(req,base+24000);m.poll_at(t+12000,300)
    assert not emitted()
    assert ask(0xffffff20,1)[1]==0
    m.sample(0xfffffff9,1)
    assert ask(12000,3)[1]==1
    print('PASS: valid sample, source, sequence, framing, native/other traffic, stale and failed scans, '
          'cold start, CRC, conflict, UART error, grant expiry, 300us guard, clock wrap')
