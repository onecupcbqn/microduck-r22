"""Proposed body namespace, isolated from UBTECH wire commands; no hardware I/O."""
import struct
HOST,BODY=1,2
POLL,STATE,READY,ACK,FINAL=range(1,6)

def crc32c(data):
    c=0xffffffff
    for b in data:
        c^=b
        for _ in range(8):c=(c>>1)^(0x82f63b78 if c&1 else 0)
    return c^0xffffffff

def seal(data):return bytes(data)+struct.pack('<I',crc32c(data))

SPECIAL={0xf3,0x3d,0xfa,0xfc,0x7d}
def encode(kind,seq,payload=b'',src=HOST,dst=BODY):
    if len(payload)>104:raise ValueError('length')
    raw=seal(struct.pack('<4BHH',2,src,dst,kind,seq&65535,len(payload))+payload)
    body=bytearray()
    for b in raw:
        if b in SPECIAL:body.extend((0x7d,b^0x20))
        else:body.append(b)
    return b'\xf3\x3c'+body+b'\x3d'

class Parser:
    def __init__(self):self.data=bytearray();self.errors=0
    def feed(self,data):
        self.data.extend(data);out=[]
        while True:
            start=self.data.find(b'\xf3\x3c')
            if start<0:self.data=self.data[-1:] if self.data[-1:]==b'\xf3' else bytearray();break
            del self.data[:start]
            end=self.data.find(b'\x3d',2);restart=self.data.find(b'\xf3\x3c',2)
            if restart>=0 and (end<0 or restart<end):self.errors+=1;del self.data[:restart];continue
            if end<0:
                if len(self.data)>235:self.errors+=1;del self.data[0];continue
                break
            encoded=bytes(self.data[2:end]);del self.data[:end+1];raw=bytearray();escape=False;bad=False
            for b in encoded:
                if escape:
                    b^=0x20;escape=False
                    if b not in SPECIAL:bad=True;break
                elif b==0x7d:escape=True;continue
                elif b in (0xfa,0xfc):bad=True;break
                raw.append(b)
            if bad or escape or not 12<=len(raw)<=116:self.errors+=1;continue
            v,src,dst,kind,seq,n=struct.unpack_from('<4BHH',raw)
            if v!=2 or n!=len(raw)-12 or struct.unpack_from('<I',raw,len(raw)-4)[0]!=crc32c(raw[:-4]):self.errors+=1;continue
            out.append(dict(src=src,dst=dst,kind=kind,seq=seq,payload=bytes(raw[8:-4])))
        return out

def ready(boot,session,token):
    if len(token)!=16 or not any(token):raise ValueError('token')
    return seal(b'DKRD'+bytes([1,1,36,0])+struct.pack('<II',boot,session)+token)

def shutdown(kind,session,token):
    if kind not in (1,2) or not session or len(token)!=16 or not any(token):raise ValueError('shutdown fields')
    return seal(b'DKSD'+bytes([1,kind,32,0])+struct.pack('<I',session)+token)

def power_state(data):
    if len(data)!=40 or data[:5]!=b'DKRQ\x02' or data[5]&~63 or data[6]!=40 or data[7]>7 or struct.unpack_from('<I',data,36)[0]!=crc32c(data[:36]):raise ValueError('power state')
    boot,session=struct.unpack_from('<II',data,8)
    if not boot:raise ValueError('boot')
    return dict(boot=boot,session=session,pending=bool(data[5]&1),armed=bool(data[5]&2),acked=bool(data[5]&4),token=data[16:32],requested_at=struct.unpack_from('<I',data,32)[0],pm_state=data[7],uv_warning=bool(data[5]&8),adc_fault=bool(data[5]&16),uart_fault=bool(data[5]&32))


LEASE,UNLOAD_REPORT=6,7
def unload_report(data):
    if len(data)!=76 or data[40:45]!=b'DKUL\x02' or data[45] not in range(1,6) or not 1<=data[46]<=15 or data[47] not in (1,2):raise ValueError('unload schema')
    if struct.unpack_from('<I',data,72)[0]!=crc32c(data[:72]):raise ValueError('unload CRC')
    state=power_state(data[:40]);boot,event=struct.unpack_from('<II',data,48)
    attempted,acked=struct.unpack_from('<HH',data,56)
    all_slots=(1<<data[46])-1
    if boot!=state['boot'] or not event or attempted&~all_slots or acked&~attempted:raise ValueError('unload identity/mask')
    if data[47]==2 and (not state['pending'] or not state['session']):raise ValueError('shutdown reason')
    if data[45]==1 and attempted!=acked or data[45]==1 and acked!=all_slots:raise ValueError('success mask')
    state['unload']=dict(event_id=event,count=data[46],reason=data[47],status=data[45],attempted=attempted,acked=acked,transaction_acks_complete=data[45]==1 and attempted==acked==all_slots,physical_unload_qualified=False)
    return state

def voltage_request(boot, target_mv, seq):
    """Queue this host frame through the existing UART owner in its host window."""
    if not 1 <= boot <= 0xffffffff or not 7000 <= target_mv <= 9300 or not 0 <= seq <= 65535:
        raise ValueError('boot, voltage or sequence outside range')
    return encode(8, seq, struct.pack('<BBIH', 1, 0, boot, target_mv))
