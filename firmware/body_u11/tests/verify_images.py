"""Verify delivered Intel HEX checksums, actual occupied addresses and vector binary."""
from pathlib import Path
import hashlib,json,struct
root=Path(__file__).resolve().parents[1]
result={}
for folder,stem in [('C011F4_BENCH','body_C011F4_BENCH'),('C011F4','body_C011F4_UNQUALIFIED')]:
    d=root/'build'/folder
    image={};base=0;eof=False
    for line in (d/(stem+'.hex')).read_text().splitlines():
        assert line.startswith(':') and not eof
        r=bytes.fromhex(line[1:]);n=r[0];off=int.from_bytes(r[1:3],'big');kind=r[3];data=r[4:-1]
        assert len(r)==n+5 and sum(r)%256==0
        if kind==4:base=int.from_bytes(data,'big')<<16
        elif kind==2:base=int.from_bytes(data,'big')<<4
        elif kind==1:eof=True
        elif kind in (3,5):continue
        else:
            assert kind==0
            for i,x in enumerate(data):
                at=base+off+i
                assert at not in image and 0x8000000<=at<0x8003000
                image[at]=x
    binary=(d/(stem+'.bin')).read_bytes()
    assert eof and bytes(image[i+0x08000000] for i in range(len(binary)))==binary and len(image)==len(binary)
    sp,pc=struct.unpack_from('<II',binary)
    assert sp==0x20001800 and pc&1 and pc-1 in image
    result[folder]={'first':hex(min(image)),'last':hex(max(image)),'bytes':len(binary),'hex_sha256':hashlib.sha256((d/(stem+'.hex')).read_bytes()).hexdigest()}
(root/'docs/verified_images.json').write_text(json.dumps(result,indent=2));print(result)
