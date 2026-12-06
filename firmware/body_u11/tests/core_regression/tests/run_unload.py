from support import *
from owner import Owner
from application import Application
from hostwire import *

TOKEN=bytes(range(1,17))
def main():
    build();h,u=libraries();p=Protocol(u);checks=[]
    def ok(v,name,detail=None):
        checks.append(dict(name=name,passed=bool(v),detail=detail));print(('PASS ' if v else 'FAIL ')+name,detail or '',flush=True)
    def setup(**kwargs):
        # Fixture proof:110us frame + configured slave delay +10us ACK,
        # round RX up to100us, then100us quiet; retain >=100us margin.
        budget=kwargs.pop('host_budget_us',max(800,kwargs.get('servo_delay',100)+400))
        b=VirtualBus(h,p,**kwargs);o=Owner(b,p,reply_window_qualified=True,transaction_us=budget);jobs=[]
        a=Application(o,lambda identity:jobs.append((b.now,identity)) or True,lambda:TOKEN)
        return b,o,a,jobs
    def run(b,o,a,to,motion=True,start=None):
        first=o.now+100 if start is None and o.now else (start or 0)
        for t in range(first,to+1,100):
            o.tick(t);a.consume()
            if motion and t%20000==0:
                for sid in range(1,16):o.move(sid,90)
    def stops(b):return [(t,d) for t,src,d in b.trace if src=='body_native']
    b,o,a,jobs=setup(stop_qualified=True);run(b,o,a,100000);v=a.sensor.current(.1)
    ok(v and v['imu_valid'] and v['battery_valid'] and v['soc_percent'] is None,'normal BMI/ADC data still reaches host before shutdown')
    b.request();run(b,o,a,160000)
    native=stops(b)
    ok(len(native)==15 and all(d==p.stop(i+1) for i,(_,d) in enumerate(native)), 'MCU emits all15 original UBTECH stop frames under explicit lease')
    ok(a.power and a.power['unload']['transaction_acks_complete'] and h.fx_ack() and not h.fx_kill(),'all15 native ACKs precede request/READY/ACK and common rail stays on')
    reports=[(t,d) for t,src,d in b.trace if src=='body' and Parser().feed(d)[0]['kind']==UNLOAD_REPORT]
    ok(native and reports and native[-1][0]+110<reports[0][0] and jobs and jobs[0][0]>reports[0][0], 'first shutdown report and injected OS job occur after last stop transaction')
    ok(not b.collisions and not o.timeouts,'leased MCU stop frames do not collide with host or servo replies')
    ok(len(stops(b))==15,'same shutdown session does not repeatedly broadcast or resend15 stops')
    ok(a.first_request_at-b.request_at<=20000,'nominal end-to-end request includes15 stop transactions within20ms',a.first_request_at-b.request_at)
    # Unqualified stop profile must remain disabled, while notifying host of inability.
    b,o,a,jobs=setup();run(b,o,a,100000);b.request();run(b,o,a,140000)
    ok(not stops(b) and a.power['unload']['status']==2 and jobs and not h.fx_ack() and not h.fx_kill(), 'default unqualified profile sends no stop; reports blocked and never arms ACK timer')
    # Deliberately missing one slave is an explicit software-transaction failure.
    b,o,a,jobs=setup(stop_qualified=True);run(b,o,a,100000,motion=False);b.muted.add(8);b.request();run(b,o,a,150000,motion=False)
    ok(len(stops(b))==15 and a.power['unload']['status']==3 and a.power['unload']['acked']==0x7fff^(1<<7) and not h.fx_ack() and not h.fx_kill(),'one missing native ACK leaves exact failure mask, no timer/confirmed cut')
    for echo in [False,True]:
        b,o,a,jobs=setup(stop_qualified=True,body_echo=echo,echo='wake_frame',mtu=1);run(b,o,a,100000);b.request();run(b,o,a,150000)
        ok(a.power and a.power['unload']['transaction_acks_complete'] and not b.collisions and not o.fault,'partial host writes and native echo handling: '+str(echo))
    # Fresh low-voltage samples trigger the actual portable prefab protection path.
    b,o,a,jobs=setup(stop_qualified=True);run(b,o,a,100000);h.fx_fault(16);raw=round(6400*4095*22/(3300*122));pending=None
    for t in range(100100,150001,100):
        b.advance(t)
        if t%5000==0:h.fx_adc(raw,1514,t//1000)
        if h.fx_state() in (3,4) and pending is None:pending=t
        o.tick(t);a.consume()
    ok(pending is not None and len(stops(b))==15 and a.first_request_at-pending<=20000 and not h.fx_kill(), 'actual6.5V policy -> MCU stop sequence -> received request within20ms',dict(pending=pending,received=a.first_request_at))
    print('starting request phase sweep',flush=True)
    sweep=[]
    for delay,step in [(100,100),(400,100),(1000,500)]:
        for phase in range(0,8000,step):
            b,o,a,jobs=setup(stop_qualified=True,servo_delay=delay,reply_max_us=max(400,delay),)
            at=80000+phase
            run(b,o,a,at)
            b.request();run(b,o,a,at+30000)
            sweep.append(dict(delay_us=delay,phase_us=phase,latency_us=None if a.first_request_at is None else a.first_request_at-b.request_at,
                acked=h.fx_lease_acked(),attempted=h.fx_lease_attempted(),status=h.fx_lease_status(),collisions=len(b.collisions),fault=o.fault))
        print('phase sweep',delay,'done',flush=True)
    nominal=[x for x in sweep if x['delay_us']<=400]
    ok(all(x['acked']==0x7fff and x['latency_us'] is not None and x['latency_us']<=20000 and not x['collisions'] for x in nominal), '100/400us model profiles complete all15 stop ACKs and full request budget across phases',dict(cases=len(nominal),max_us=max((x['latency_us'] or 999999) for x in nominal)))
    slow=[x for x in sweep if x['delay_us']==1000]
    ok(any(x['acked']!=0x7fff or x['fault'] for x in slow),'slow profile remains a visible unmet complete-unload requirement',slow[:2])
    throughput=[]
    for delay in [100,400,1000]:
        b,o,a,jobs=setup(stop_qualified=True,servo_delay=delay,reply_max_us=max(400,delay));run(b,o,a,599000)
        count=sum(b.moves.values());throughput.append(dict(delay_us=delay,frames=count,required=450,meets=count>=450,host_fault=o.fault,collisions=len(b.collisions)))
    ok(all(x['meets'] and not x['collisions'] for x in throughput[:2]),'qualified100/400us fixtures retain all15 motors at50Hz after deadline admission changes',throughput[:2])
    result=dict(checks=checks,passed=sum(x['passed'] for x in checks),total=len(checks),phase_sweep=sweep,throughput=throughput,
        full_function_pass=False,scope='Actual C unload/portable power/BMI core and frozen UBTECH stop constructor; software ACK/order proof only. IDs1..15, slave reply, qualified stop semantics/ADC/OE/ISR timing are fixtures; no physical torque, voltage, Linux/ROS or target qualification.')
    (ROOT/'results/unload.json').write_text(json.dumps(result,ensure_ascii=False,indent=2));print('RESULT',result['passed'],result['total'],throughput,flush=True)
    return int(result['passed']!=result['total'])
if __name__=='__main__':raise SystemExit(main())
