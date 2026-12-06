"""Nonblocking UBTECH/body owner candidate. Tick uses monotonic microseconds.

Real adapters must bound each call and qualify UART-TC, OE and reply windows.
No method here flashes, invokes OS shutdown, or opens a physical serial port.
"""
from dataclasses import dataclass,field
import heapq
from hostwire import HOST,BODY,POLL,STATE,LEASE,UNLOAD_REPORT,Parser,encode

@dataclass
class Job:
    name:str
    wire:bytes
    response:str='none' # none, ack, frame, body
    sid:int=0
    seq:int=0
    priority:int=10
    expires:int|None=None
    sent:int=0
    rx:bytearray=field(default_factory=bytearray)
    start:int|None=None
    deadline:int|None=None

class Owner:
    def __init__(self,port,protocol,*,reply_window_qualified=False,transaction_us=800,poll_us=8000,quiet_us=100):
        if not 0<transaction_us<20000 or not 0<poll_us<=10000 or not 0<quiet_us<1000:raise ValueError('budget')
        self.port=port;self.protocol=protocol;self.qualified=reply_window_qualified
        self.budget=transaction_us;self.period=poll_us;self.quiet=quiet_us
        self.queue=[];self.names=set();self.order=0;self.seq=0;self.active=None;self.parser=Parser()
        self.now=0;self.last_rx=-quiet_us;self.blocked_until=0;self.next_poll=0
        self.shutting=False;self.paused=False;self.takeover=False;self.exclusive=False;self.fault=None
        self.completed=[];self.states=[];self.events=[];self.timeouts=0;self.unexpected=0;self.dropped=0;self.latest={}
        self.body_boot=0;self.stop_seen=0;self.motion_ready=False
        self.body_lost=False
    def submit(self,j):
        if self.fault or self.takeover or ((self.shutting or self.paused) and j.priority>0):return False
        if j.name in self.names:
            if not j.name.startswith('move:'):return False
            for i,row in enumerate(self.queue):
                if row[2].name==j.name:self.queue[i]=(row[0],row[1],j);return True
            self.latest[j.name]=j;return True # finish current on-wire frame, then latest target
        if not j.wire or len(j.wire)>235:raise ValueError('wire size')
        # Leave capacity for power/control traffic; no infinite target backlog.
        if len(self.queue)>=60 and j.priority>0:self.dropped+=1;return False
        if len(self.queue)>=64:
            normal=[i for i,x in enumerate(self.queue) if x[2].priority>0]
            if not normal:self.fault='control queue overflow';return False
            row=self.queue.pop(normal[-1]);self.names.discard(row[2].name);heapq.heapify(self.queue);self.dropped+=1
        self.order+=1;self.names.add(j.name);heapq.heappush(self.queue,(j.priority,self.order,j));return True
    def move(self,sid,angle,time_ms=100):
        if not self.qualified:return False
        wire=self.protocol.move(sid,angle,time_ms)
        return self.submit(Job(f'move:{sid}',wire,'ack',sid=sid,expires=self.now+20000))
    def enter_shutdown(self):
        self.latest.clear()
        self.shutting=True;self.queue=[x for x in self.queue if x[2].priority==0];heapq.heapify(self.queue)
        self.names={x[2].name for x in self.queue}
        if self.active:self.names.add(self.active.name)
    def set_paused(self,paused):
        self.paused=paused
        if paused:
            self.latest.clear();self.queue=[x for x in self.queue if x[2].priority==0];heapq.heapify(self.queue)
            self.names={x[2].name for x in self.queue}
            if self.active:self.names.add(self.active.name)
    def request_kernel_takeover(self,qualified=False):
        if not qualified:return False
        self.takeover=True;self.queue.clear();self.names={self.active.name} if self.active else set();return True
    def finish(self,status,value=None):
        j=self.active;self.active=None;self.names.discard(j.name)
        self.completed.append(dict(at=self.now,status=status,job=j.name,elapsed=self.now-j.start,value=value))
        self.blocked_until=self.now+self.quiet
        successor=self.latest.pop(j.name,None)
        if successor:self.submit(successor)
    def stripped_rx(self,j):
        raw=bytes(j.rx);frame=j.wire[-10:]
        if raw.startswith(j.wire):return raw[len(j.wire):]
        if len(j.wire)==11 and raw.startswith(frame):return raw[10:]
        return raw
    def write_some(self,j):
        while self.write_credits and j.sent<len(j.wire) and self.now<j.deadline:
            self.write_credits-=1
            n=self.port.write_nonblocking(j.wire[j.sent:],self.now)
            if n<0 or n>len(j.wire)-j.sent:raise RuntimeError('write contract')
            j.sent+=n
            if not n:break
    def tick(self,now):
        if now<self.now:raise ValueError('host monotonic clock moved backwards')
        self.now=now
        if self.exclusive:return
        self.write_credits=32
        rx=self.port.read_nonblocking(now)
        if rx:self.last_rx=now
        frames=self.parser.feed(rx)
        j=self.active
        if j and rx:
            j.rx.extend(rx)
            if len(j.rx)>512:del j.rx[:-256]
        for f in frames:
            if (j and j.response=='lease' and j.sent==len(j.wire) and self.port.tx_fully_empty(now) and now<=j.deadline and
                f['src']==BODY and f['dst']==HOST and ((f['kind']==STATE and len(f['payload'])==104) or (f['kind']==UNLOAD_REPORT and len(f['payload'])==76)) and f['seq']==j.seq):
                f['observation_us']=j.start # conservative age: do not erase wire transit time
                self.states.append((now,f));self.finish('ok',f);j=None
            else:self.unexpected+=1
        if j:
            if j.sent<len(j.wire) and now<j.deadline:
                # Bounded work per tick, including short nonblocking OS writes.
                self.write_some(j)
            drained=j.sent==len(j.wire) and self.port.tx_fully_empty(now)
            raw=self.stripped_rx(j)
            if drained and j.response=='none':self.finish('ok');j=None
            elif drained and now<=j.deadline and j.response=='ack' and now-self.last_rx>=self.quiet and raw==bytes([(0xaa+j.sid)&255]):
                self.finish('ok',raw);j=None
            elif drained and now<=j.deadline and j.response=='frame':
                expected_header=j.wire[1:3]
                for i in range(max(0,len(raw)-9)):
                    candidate=raw[i:i+10]
                    if candidate!=j.wire[-10:] and candidate[:2]==expected_header and candidate[2]==j.sid and candidate[3] in (0,0xaa) and self.protocol.valid(candidate):
                        self.finish('ok',candidate);j=None;break
            if j and now>=j.deadline:
                self.timeouts+=1
                if j.response=='lease':
                    self.body_lost=True;self.motion_ready=False;self.set_paused(True)
                if not drained:self.fault='TX did not fully drain'
                elif not self.qualified:self.fault='unqualified late-reply window'
                self.finish('timeout');self.parser=Parser()
        if self.fault:return
        if self.takeover:
            if (not self.active and now>=self.blocked_until and now-self.last_rx>=self.quiet and
                self.port.tx_fully_empty(now) and self.port.bus_idle(now)):
                self.exclusive=True;self.events.append((now,'kernel owner granted'))
            return
        if now>=self.next_poll:
            self.seq=(self.seq+1)&65535
            grant=bytes([2,0])+int(11000).to_bytes(2,'little')+self.body_boot.to_bytes(4,'little')+self.stop_seen.to_bytes(4,'little')
            self.submit(Job('state',encode(LEASE,self.seq,grant),'lease',seq=self.seq,priority=0))
            self.next_poll=now+self.period
        if not self.active and now>=self.blocked_until and now-self.last_rx>=self.quiet and self.port.bus_idle(now):
            while self.queue:
                if self.queue[0][2].priority>0 and not self.motion_ready:break
                _,_,j=heapq.heappop(self.queue)
                if j.expires is not None and now>j.expires:self.names.discard(j.name);self.dropped+=1;continue
                budget=(11000+len(j.wire)*10+100 if j.response=='lease' else max(self.budget,len(j.wire)*10+300))
                if j.name!='state' and now+budget+self.quiet>self.next_poll:
                    heapq.heappush(self.queue,(j.priority,_,j));break
                j.start=now;j.deadline=now+budget;self.active=j;self.parser=Parser();self.events.append((now,'start',j.name))
                self.write_some(j);break
