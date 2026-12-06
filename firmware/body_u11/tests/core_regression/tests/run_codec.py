from support import *
from hostwire import *
h,u=libraries();checks=[]
h.fx_encode.argtypes=[C.POINTER(C.c_uint8),C.c_int,C.c_int,C.c_int,C.c_uint16,C.POINTER(C.c_uint8),C.c_uint16]
h.codec_decode.argtypes=[C.POINTER(C.c_uint8),C.c_uint16,C.POINTER(C.c_uint8)]
count=0;max_n=0
payloads=[bytes([seed])*n for n in range(105) for seed in range(0,256,17)]
payloads += [bytes((i+start)&255 for i in range(104)) for start in range(256)]
for i,data in enumerate(payloads):
    wire=encode(UNLOAD_REPORT,i,data);out=(C.c_uint8*235)();inp=(C.c_uint8*len(data)).from_buffer_copy(data)
    n=h.fx_encode(out,HOST,BODY,UNLOAD_REPORT,i,inp,len(data));assert bytes(out[:n])==wire
    captured=(C.c_uint8*104)();decoded=h.codec_decode((C.c_uint8*len(wire)).from_buffer_copy(wire),len(wire),captured)
    assert decoded==len(data) and bytes(captured[:decoded])==data
    assert Parser().feed(wire)[0]['payload']==data
    assert b'\xfa\xaf' not in wire and b'\xfc\xcf' not in wire and len(wire)<=235
    count+=1;max_n=max(max_n,len(wire))
checks.append(dict(name='independent C/Python v2 codecs and native-header isolation across lengths0..104 and all byte values',passed=True,cases=count,max_wire=max_n))
data=bytes([0xfa,0xfc,0xf3,0x3d,0x7d])*20;wire=encode(LEASE,1,data)
parser=Parser();decoded=[]
for b in b'junk\xf3\x3c\x7d'+wire:decoded.extend(parser.feed(bytes([b])))
assert len(decoded)==1 and decoded[0]['payload']==data
checks.append(dict(name='one-byte fragmentation resynchronizes across partial escape and all escaped control bytes',passed=True))
bad_esc=b'\xf3\x3c\x7d\x00\x3d';out=(C.c_uint8*104)()
assert not Parser().feed(bad_esc) and h.codec_decode((C.c_uint8*len(bad_esc)).from_buffer_copy(bad_esc),len(bad_esc),out)==-1
raw=seal(struct.pack('<4BHH',1,HOST,BODY,LEASE,1,0));old=b'\xf3\x3c'+bytes(x for b in raw for x in (0x40+(b>>4),0x40+(b&15)))+b'\x3d'
assert not Parser().feed(old) and h.codec_decode((C.c_uint8*len(old)).from_buffer_copy(old),len(old),out)==-1
checks.append(dict(name='invalid escapes and predecessor v1 frames are rejected, no silent mixed-version interoperability',passed=True))
result=dict(checks=checks,passed=len(checks),total=len(checks),scope='actual C codec and independent Python codec, no UART/hardware integrity claim')
(ROOT/'results/codec.json').write_text(json.dumps(result,indent=2));print(json.dumps(result))
