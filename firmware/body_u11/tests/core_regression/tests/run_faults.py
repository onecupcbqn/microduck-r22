from support import *
from owner import Owner
from application import Application
from hostwire import *

TOKEN=bytes(range(1,17));GRANT=bytes([2,0])+int(11000).to_bytes(2,'little')+bytes(8)
def main():
    h,u=libraries();p=Protocol(u);checks=[]
    def ok(v,name,detail=None):
        checks.append(dict(name=name,passed=bool(v),detail=detail));print(('PASS ' if v else 'FAIL ')+name,detail or '',flush=True)
    def fresh(**kw):return VirtualBus(h,p,stop_qualified=True,**kw)
    def send(b,wire,duration=14000):
        b.schedule('host',wire,b.now);b.advance(b.now+duration)
    def stops(b):return [(t,d) for t,src,d in b.trace if src=='body_native']
    for name,wire in [
        ('wrong source',encode(LEASE,1,GRANT,src=BODY)),('wrong destination',encode(LEASE,1,GRANT,dst=HOST)),
        ('short grant',encode(LEASE,1,GRANT[:-1])),('small duration',encode(LEASE,1,bytes([2,0,1,0])+bytes(8))),
        ('large duration',encode(LEASE,1,bytes([2,0,255,255])+bytes(8))),('wrong version',encode(LEASE,1,bytes([99])+GRANT[1:])),
        ('old v1 grant payload',encode(LEASE,1,bytes([1,0])+int(11000).to_bytes(2,'little'))),
        ('future receipt',encode(LEASE,1,GRANT[:4]+struct.pack('<II',1,999))),
        ('legacy POLL',encode(POLL,1)),
    ]:
        b=fresh();b.request();send(b,wire)
        ok(not stops(b) and not any(src=='body' for _,src,_ in b.trace) and not h.fx_ack() and not h.fx_kill(),name+' cannot acquire lease or bypass MCU stop gate')
    # Stale RX capture is not refreshed by the time of servicing the queue.
    b=fresh();b.request();b.advance(10000)
    for i,x in enumerate(encode(LEASE,1,GRANT)):h.fx_feed(x,100+i*10)
    b.advance(15000)
    ok(not stops(b) and not h.fx_lease_active(),'stale granted frame uses captured timestamps and is rejected')
    b=fresh();b.request();send(b,encode(READY,0,ready(1,1,TOKEN)));send(b,encode(ACK,0,shutdown(1,1,TOKEN)))
    ok(not h.fx_armed() and not h.fx_ack() and not h.fx_kill(),'READY/ACK cannot authorize countdown before all15 MCU stop transactions')
    b=fresh();b.request();wire=encode(LEASE,1,GRANT);b.schedule('host',wire,b.now);marked=None
    for t in range(10,14001,10):
        b.advance(t)
        if h.fx_request_sent() and marked is None:marked=t
    reports=[(t,d) for t,src,d in b.trace if src=='body']
    ok(marked is not None and reports and marked>=reports[0][0]+len(reports[0][1])*10+50 and not h.fx_ack(),'request_sent is marked only after actual report drain/OE release, without waiting for READY',marked)
    # Unknown host timing means normal motor commands are disabled by default.
    b=fresh();o=Owner(b,p)
    ok(not o.move(1,90),'host movement defaults off without reply-window qualification')
    # UART error/overflow is latched until explicit target recovery, not a clean new lease.
    b=fresh();b.request();h.fx_uart_fault();send(b,encode(LEASE,1,GRANT))
    ok(not stops(b) and not h.fx_ack() and not h.fx_kill(),'UART error latches inhibit; new grant cannot silently clear error')
    b=fresh();b.request();send(b,encode(LEASE,1,GRANT),duration=500)
    for i in range(70):h.fx_feed(0x66,b.now)
    b.advance(15000)
    ok(h.fx_lease_status()==5 and not h.fx_ack() and not h.fx_kill(),'native RX buffer overflow remains bounded and cannot authorize cut')
    # Real modeled UART never reports drain; no later body frame may be launched.
    b=fresh();b.request();send(b,encode(LEASE,1,GRANT),duration=len(encode(LEASE,1,GRANT))*10+70)
    h.fx_done(0);b.advance(20000)
    ok(len(stops(b))<=1 and not any(src=='body' for _,src,_ in b.trace) and not h.fx_request_sent() and not h.fx_ack() and not h.fx_kill(),'failed TX drain inhibits subsequent native/status TX instead of assuming OE released')
    # Body stopped servicing after granting a lease. On resume it must not emit a late packet.
    b=fresh();b.request();b.body_stalls=[(len(encode(LEASE,1,GRANT))*10+20,14000)];send(b,encode(LEASE,1,GRANT),duration=20000)
    ok(not stops(b) and not any(src=='body' for _,src,_ in b.trace) and not h.fx_kill(),'expired grant after main-service stall produces no late body TX')
    # Cross microsecond wrap with real body lease/stop/ACK code, not a Python timestamp reset.
    b=fresh();b.now=0xfffff800
    assert h.fx_init(1,b.now//1000,b.now,0,1) and h.fx_lease_init(1,400)
    b.request();send(b,encode(LEASE,65535,GRANT))
    ok(len(stops(b))==15 and h.fx_lease_acked()==0x7fff and not b.collisions and not h.fx_kill(),'MCU native stop and granted-window deadlines survive32bit microsecond wrap')
    b=fresh();wire=encode(LEASE,1,GRANT);b.now=(1<<32)-len(wire)*10-50
    assert h.fx_init(1,b.now//1000,b.now&0xffffffff,0,1) and h.fx_lease_init(1,400)
    b.request();send(b,wire)
    native=stops(b);reports=[(t,d) for t,src,d in b.trace if src=='body'];payload=Parser().feed(reports[0][1])[0]['payload']
    ok(native[0][0]==1<<32 and struct.unpack_from('<I',payload,68)[0]==reports[0][0]-native[0][0], 'first stop at exact microsecond zero is a valid timestamp, not an uninitialized sentinel')
    # Fault qualification counterexample: actual replies exceed the falsely asserted profile.
    b=fresh(servo_delay=7000,reply_max_us=400);o=Owner(b,p,reply_window_qualified=True);a=Application(o,lambda _:True,lambda:TOKEN)
    b.request()
    for t in range(0,35001,100):o.tick(t);a.consume()
    ok(bool(b.collisions) and not h.fx_ack() and not h.fx_kill(),'false reply-time qualification is exposed by overlapping late native ACKs',dict(collisions=len(b.collisions),status=h.fx_lease_status()))
    # Body replies dropped: owner has no qualified reply window and therefore stops transmitting.
    b=fresh();b.drop_body=True;o=Owner(b,p);a=Application(o,lambda _:True,lambda:TOKEN)
    for t in range(0,25001,100):o.tick(t);a.consume()
    ok(o.fault is not None and not h.fx_ack() and not h.fx_kill(),'lost lease response without qualification faults visibly and preserves common rail',o.fault)
    # Unit corruption of authorization frames cannot start native stop transmission.
    wire=encode(LEASE,1,GRANT);rejected=0
    for bit in range(len(wire)*8):
        b=fresh();b.request();bad=bytearray(wire);bad[bit//8]^=1<<(bit%8);send(b,bad)
        rejected+=not stops(b) and not h.fx_ack() and not h.fx_kill()
    ok(rejected==len(wire)*8,'all single-bit grant corruptions reject bus ownership',rejected)
    assert not h.fx_init(0,0,0,0,1) and not h.fx_lease_init(1,400)
    for t in range(0,2000,10):h.fx_tick(t//1000,t);h.fx_feed(0xfa,t);h.fx_done(1)
    out=(C.c_uint8*235)()
    ok(h.fx_take(out)==0 and not h.fx_ack() and not h.fx_kill(),'failed/unqualified startup leaves wrapper callbacks inert instead of dereferencing an absent hub')
    result=dict(checks=checks,passed=sum(x['passed'] for x in checks),total=len(checks),scope='Actual C wrapper/native lease parser and state machine with qualified fixture windows. Not physical UART errors, target watchdog, or actual servo torque qualification.')
    (ROOT/'results/faults.json').write_text(json.dumps(result,ensure_ascii=False,indent=2));print('RESULT',result['passed'],result['total'])
    return int(result['passed']!=result['total'])
if __name__=='__main__':raise SystemExit(main())
