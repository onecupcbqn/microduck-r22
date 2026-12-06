from pathlib import Path
import ctypes as C,subprocess,sys,heapq,json
ROOT=Path(__file__).resolve().parents[1]
PRE=Path('/home/ubuntu/.t3/projects/project/microduck/dual_board_validation_20261111/assurance_ubtech_e2e_20261111')
OLD=Path('/home/ubuntu/.t3/projects/project/microduck/dual_board_validation_20261111/inputs/firmware')
UB=Path('/home/ubuntu/.t3/projects/project/microduck/dual_board_validation_20261111/assurance_ubtech_20261111')
sys.path.insert(0,str(PRE/'candidates'))
sys.path.insert(0,str(ROOT/'candidates'))

def build():
    sources=[ROOT/'candidates'/n for n in ['body_sensor.c','hub.c','boot_store.c','fixed_math.c']]+[ROOT/'candidates/link.c',ROOT/'candidates/lease.c',ROOT/'tests/hub_fixture.c',ROOT/'tests/codec_fixture.c',PRE/'tests/boot_fixture.c']+[ROOT/'candidates'/Path(n).name for n in ['R22_power_control/power_control.c','R22_shutdown_bus/shutdown_bus.c','R22_uv_shutdown/uv_shutdown.c','R22_prefab_policy/prefab_uv.c','R22_button_control/button_control.c']]
    includes=['-I'+str(ROOT/'candidates'),'-I'+str(PRE/'candidates')]+['-I'+str(OLD/n) for n in ['R22_power_control','R22_shutdown_bus','R22_uv_shutdown','R22_prefab_policy','R22_button_control']]
    flags=['-DBODY_REQUIRE_LEASE=1','-fshort-enums','-O1','-g','-Wall','-Wextra','-Werror','-fPIC','-fsanitize=undefined']
    objects=[];commands=[]
    for i,src in enumerate(sources):
        obj=ROOT/'build'/f'core{i}.o';cmd=['gcc','-std=c11',*flags,*includes,'-c',str(src),'-o',str(obj)]
        q=subprocess.run(cmd,capture_output=True,text=True);commands.append(cmd)
        if q.returncode:raise RuntimeError(q.stderr)
        objects.append(str(obj))
    cmd=['gcc','-shared','-fsanitize=undefined',*objects,'-o',str(ROOT/'build/core.so')]
    commands.append(cmd);subprocess.run(cmd,check=True)
    cmd=['g++','-std=c++17',*flags,'-shared','-I'+str(PRE/'tests'),'-I'+str(UB/'inputs/firmware'),str(ROOT/'tests/ubtech_wrapper.cpp'),str(UB/'inputs/firmware/UbtechProtocol.cpp'),'-o',str(ROOT/'build/ubtech.so')]
    commands.append(cmd);subprocess.run(cmd,check=True)
    (ROOT/'results/build_commands.json').write_text(json.dumps(commands,indent=2))

def libraries():
    h=C.CDLL(str(ROOT/'build/core.so'));u=C.CDLL(str(ROOT/'build/ubtech.so'))
    h.fx_init.argtypes=[C.c_uint32,C.c_uint32,C.c_uint32,C.c_int,C.c_int]
    h.fx_tick.argtypes=[C.c_uint32,C.c_uint32];h.fx_feed.argtypes=[C.c_uint8,C.c_uint32]
    h.fx_take.argtypes=[C.POINTER(C.c_uint8)];h.fx_done.argtypes=[C.c_int]
    h.fx_lease_init.argtypes=[C.c_int,C.c_int];h.fx_fault.argtypes=[C.c_uint32]
    h.fx_key.argtypes=[C.c_uint32,C.c_int,C.c_int]
    h.fx_adc.argtypes=[C.c_uint16,C.c_uint16,C.c_uint32]
    u.ub_move.argtypes=[C.POINTER(C.c_uint8),C.c_int,C.c_int,C.c_int]
    u.ub_stop.argtypes=[C.POINTER(C.c_uint8),C.c_int]
    u.ub_query.argtypes=[C.POINTER(C.c_uint8),C.c_int,C.c_int]
    u.ub_valid.argtypes=[C.POINTER(C.c_uint8)]
    u.ub_frame.argtypes=[C.POINTER(C.c_uint8),*[C.c_int]*7]
    return h,u

class Protocol:
    def __init__(self,lib):self.lib=lib
    def move(self,sid,angle,ms=100):
        out=(C.c_uint8*11)();n=self.lib.ub_move(out,sid,angle,ms)
        if not n:raise ValueError('UBTECH address/angle/time')
        return bytes(out[:n])
    def stop(self,sid):
        out=(C.c_uint8*11)();n=self.lib.ub_stop(out,sid)
        if not n:raise ValueError('UBTECH stop address')
        return bytes(out[:n])
    def valid(self,p):return len(p)==10 and bool(self.lib.ub_valid((C.c_uint8*10).from_buffer_copy(p)))
    def frame(self,sid,cmd=0xaa,a=0,b=0,c=0,d=0,firmware=False):
        out=(C.c_uint8*10)();self.lib.ub_frame(out,sid,cmd,a,b,c,d,firmware);return bytes(out)

class VirtualBus:
    """10us character/event model; real C hub and actual UBTECH packet helper.
    Registers, IRQ, calibrated ADC and slave timing are explicit fixtures.
    """
    def __init__(self,hub,protocol,*,echo='none',servo_delay=100,mtu=235,kernel=False,timer=True,boot=1,stop_qualified=False,reply_max_us=400,body_echo=False):
        self.body_echo=body_echo;self.h=hub;self.protocol=protocol;self.echo=echo;self.servo_delay=servo_delay;self.mtu=mtu
        self.now=0;self.host_end=0;self.line_end=0;self.body_end=None;self.events=[];self.order=0;self.rx=bytearray();self.host_bytes=bytearray()
        self.trace=[];self.intervals=[];self.collisions=[];self.stuck_tx=False;self.noise=False;self.muted=set();self.drop_body=False;self.echo_left=0
        self.moves={i:0 for i in range(1,16)};self.released=0;self.request_at=None
        self.body_stalls=[];self.body_fifo=[];self.body_overrun=False
        assert self.h.fx_init(boot,0,0,kernel,timer)
        assert self.h.fx_lease_init(stop_qualified,reply_max_us)
    def schedule(self,src,data,start):
        end=start+10*len(data)
        for a,b,other in self.intervals:
            if start<b and end>a:self.collisions.append((start,src,a,b,other))
        self.intervals.append((start,end,src))
        self.line_end=max(self.line_end,end);self.trace.append((start,src,bytes(data)))
        for i,b in enumerate(data):self.order+=1;heapq.heappush(self.events,(start+10*(i+1),self.order,src,b))
        if src in ('body','body_native'):self.body_end=end+50 # modeled UART-TC + release guard
        return end
    def advance(self,to):
        while self.now<to:
            self.now=min(self.now+10,to)
            stalled=any(a<=self.now<b for a,b in self.body_stalls)
            if not stalled:self.h.fx_tick((self.now//1000)&0xffffffff,self.now&0xffffffff)
            while self.events and self.events[0][0]<=self.now:
                at,_,src,b=heapq.heappop(self.events)
                if src in ('host','body_native'):
                    if src=='host' or self.body_echo:self.body_fifo.append((at,b))
                    if src=='body_native':self.rx.append(b)
                    self.host_bytes.append(b);self._servo_scan(at)
                    if src=='host' and self.echo=='wake_frame':self.rx.append(b)
                    elif src=='host' and self.echo=='frame':
                        if self.echo_left:self.rx.append(b);self.echo_left-=1
                        elif b in (0xfa,0xfc):self.rx.append(b);self.echo_left=9
                        elif b:self.rx.append(b)
                elif src=='body':
                    if not self.drop_body:self.rx.append(b)
                else:self.rx.append(b);self.body_fifo.append((at,b))
            if len(self.body_fifo)>256:self.body_overrun=True;self.body_fifo.clear()
            if self.body_end is not None and self.now>=self.body_end:
                self.h.fx_done(1);self.body_end=None
            if not stalled:
                if self.body_overrun:self.h.fx_uart_fault();self.body_overrun=False;self.body_fifo.clear()
                for at,b in self.body_fifo:self.h.fx_feed(b,at&0xffffffff)
                self.body_fifo.clear()
                out=(C.c_uint8*235)();n=self.h.fx_take(out)
                if n:self.schedule('body_native' if n==11 else 'body',bytes(out[:n]),self.now)
    def _servo_scan(self,at):
        b=self.host_bytes
        while len(b)>=2:
            if b[:2] not in (b'\xfa\xaf',b'\xfc\xcf'):
                del b[0];continue
            if len(b)<10:return
            p=bytes(b[:10]);del b[:10]
            if not self.protocol.valid(p):continue
            sid=p[2]
            if sid not in self.moves or sid in self.muted:continue
            if p[:2]==b'\xfc\xcf' and p[3]==1:
                reply=self.protocol.frame(sid,a=0xd3,b=0x18,c=0x11,d=1,firmware=True)
            elif p[3]==1:
                self.moves[sid]+=1
                if p[4]==255:self.released+=1
                reply=bytes([(0xaa+sid)&255])
            elif p[3] in (2,3):
                if p[3]==2:self.released+=1
                reply=self.protocol.frame(sid,d=140)
            else:continue
            self.schedule('servo',reply,at+self.servo_delay)
    def read_nonblocking(self,now):
        self.advance(now);out=bytes(self.rx);self.rx.clear()
        if self.noise:out+=b'garbage'
        return out
    def write_nonblocking(self,data,now):
        if self.stuck_tx:return 0
        data=bytes(data[:self.mtu]);start=max(now,self.host_end)
        self.host_end=self.schedule('host',data,start);return len(data)
    def tx_fully_empty(self,now):return not self.stuck_tx and now>=self.host_end
    def bus_idle(self,now):
        # No oracle about a future delayed reply: only the wire's current state.
        return not self.noise and not any(a<=now<b for a,b,_ in self.intervals)
    def request(self):self.h.fx_request();self.request_at=self.now
