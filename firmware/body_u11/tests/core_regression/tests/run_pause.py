from support import *
from owner import Owner
from application import Application
from hostwire import *

TOKEN=bytes(range(1,17))
def main():
    h,u=libraries();p=Protocol(u);checks=[]
    def ok(v,name,detail=None):
        checks.append(dict(name=name,passed=bool(v),detail=detail));print(('PASS ' if v else 'FAIL ')+name,detail or '',flush=True)
    def setup(**kw):
        b=VirtualBus(h,p,**kw);o=Owner(b,p,reply_window_qualified=True);jobs=[]
        a=Application(o,lambda x:jobs.append((b.now,x)) or True,lambda:TOKEN)
        return b,o,a,jobs
    def drive(b,o,a,end,*,pressed=False,motion=False):
        first=o.now+100 if o.now else 0
        for t in range(first,end+1,100):
            b.advance(t)
            if t%5000==0:h.fx_key(t//1000,1,pressed)
            o.tick(t);a.consume()
            if motion and t%20000==0:
                for sid in range(1,16):o.move(sid,110)
    def stops(b):return [(t,d) for t,src,d in b.trace if src=='body_native']
    def moves(b,after=0):return [(t,d) for t,src,d in b.trace if t>=after and src=='host' and len(d)==11 and d[1:3]==b'\xfa\xaf' and d[4]==1 and d[5]!=255]
    b,o,a,jobs=setup(stop_qualified=True)
    drive(b,o,a,100000,motion=True);drive(b,o,a,200000,pressed=True,motion=True);drive(b,o,a,500000,motion=True)
    ok(h.fx_state()==2 and h.fx_event()==1 and len(stops(b))==15 and a.stop_epoch==1 and o.paused and not h.fx_kill(),'real debounced short press ->15 MCU stops -> paused host, common rail retained')
    ok(not moves(b,stops(b)[-1][0]+110) and not o.move(1,50),'no host motion is sent after pause stop set completes')
    sample=a.sensor.current(.5)
    ok(sample and sample['imu_valid'] and sample['battery_valid'] and sample['age']<=50 and sample['adc_age']<=100,'paused robot resumes full IMU/battery telemetry after event receipt',dict(imu_age=sample['age'],adc_age=sample['adc_age']))
    drive(b,o,a,600000,pressed=True);drive(b,o,a,700000)
    ok(h.fx_state()==1 and not o.paused and o.motion_ready and len(stops(b))==15,'second short press resumes after prior stop without a redundant15-stop burst')
    ok(not moves(b,620000) and not o.queue and not o.latest,'resume does not replay queued or coalesced old targets')
    fresh_at=o.now
    for sid in range(1,16):assert o.move(sid,30)
    drive(b,o,a,740000)
    fresh=moves(b,fresh_at)
    ok(len(fresh)==15 and all(d[5]==30 for _,d in fresh),'only newly submitted targets are sent after resume')
    drive(b,o,a,800000);drive(b,o,a,900000,pressed=True);drive(b,o,a,980000)
    ok(h.fx_state()==2 and h.fx_event()==2 and len(stops(b))==30 and a.stop_epoch==2,'every pause has a new event and its own15-stop set')
    drive(b,o,a,3100000,pressed=True)
    ok(h.fx_state() in (3,4) and h.fx_event()==3 and len(stops(b))==45 and h.fx_ack() and len(jobs)==1 and not h.fx_kill(),'real2s long press during pause -> shutdown stop event -> one injected OS job/ACK')
    # Pause and resume can both happen while the host does not grant a slot.
    b,o,a,jobs=setup(stop_qualified=True);drive(b,o,a,100000)
    for sid in range(1,16):assert o.move(sid,210)
    h.fx_pause();h.fx_pause();assert h.fx_state()==1
    drive(b,o,a,140000)
    end=stops(b)[-1][0]+110
    ok(len(stops(b))==15 and a.stop_epoch==1 and not o.paused and not moves(b,end) and not o.queue and not o.latest,'pause+resume before next grant still stops and clears old targets even though current state is RUNNING')
    # Missing qualifications/ACKs cannot be bypassed by a resume event.
    b,o,a,jobs=setup();drive(b,o,a,100000);h.fx_pause();drive(b,o,a,140000);h.fx_pause();drive(b,o,a,180000)
    ok(not stops(b) and h.fx_state()==1 and not a.stop_ok and o.paused and not o.move(1,80) and not h.fx_kill(),'unqualified pause remains blocked after resume; no fictitious physical stop')
    b,o,a,jobs=setup(stop_qualified=True);drive(b,o,a,100000);b.muted.update(range(1,16));h.fx_pause();drive(b,o,a,140000);h.fx_pause();drive(b,o,a,180000)
    reports=[Parser().feed(d)[0]['payload'] for _,src,d in b.trace if src=='body' and Parser().feed(d)[0]['kind']==UNLOAD_REPORT]
    ok(not a.stop_ok and o.paused and reports and all(struct.unpack_from('<I',d,68)[0]==0 for d in reports) and not h.fx_kill(),'all missing native ACKs report failed masks and zero/invalid elapsed, resume remains inhibited')
    # Repeated delivery must not clear a new target after successful resume.
    b,o,a,jobs=setup(stop_qualified=True);drive(b,o,a,100000);h.fx_pause();h.fx_pause();drive(b,o,a,140000)
    report=next(d for _,src,d in b.trace if src=='body' and Parser().feed(d)[0]['kind']==UNLOAD_REPORT)
    assert o.move(1,35)
    frame=Parser().feed(report)[0];frame['observation_us']=o.now;o.states.append((o.now,frame));a.consume()
    drive(b,o,a,145000)
    ok(any(d[3]==1 and d[5]==35 for _,d in moves(b,140000)),'duplicate stop report does not erase fresh post-resume target')
    # A lost report is retried with the same event, not another native burst.
    b,o,a,jobs=setup(stop_qualified=True);drive(b,o,a,100000);b.drop_body=True;h.fx_pause();drive(b,o,a,125000);b.drop_body=False;drive(b,o,a,170000)
    ok(a.stop_epoch==1 and len(stops(b))==15 and o.paused and a.sensor.current(.17)['imu_valid'],'lost event report is resent until receipt; no repeated stop burst and telemetry recovers')
    b,o,a,jobs=setup(stop_qualified=True);drive(b,o,a,100000,motion=True);b.drop_body=True;drive(b,o,a,135000,motion=True)
    timeout=next(x['at'] for x in o.completed if x['job']=='state' and x['status']=='timeout')
    ok(o.body_lost and o.paused and not o.motion_ready and not moves(b,timeout) and not o.move(1,80),'missing body response inhibits motion even when transport late-window qualification is true')
    b.drop_body=False;drive(b,o,a,170000)
    ok(not o.body_lost and not o.paused and o.motion_ready and not moves(b,135000),'validated body recovery clears loss state and replays no queued targets')
    # UV overtakes a pause while its actual native transactions are running.
    b,o,a,jobs=setup(stop_qualified=True);drive(b,o,a,100000);h.fx_pause();injected=False;pending=None
    for t in range(100100,150001,100):
        b.advance(t)
        if not injected and len(stops(b))>=5:
            h.fx_adc(round(6400*4095*22/(3300*122)),1514,t//1000);injected=True
        if h.fx_state() in (3,4) and pending is None:pending=t
        o.tick(t);a.consume()
    ok(injected and pending is not None and len(stops(b))==15 and a.power['unload']['reason']==2 and a.stop_epoch==2 and h.fx_ack() and a.first_request_at-pending<=20000 and not b.collisions,'UV preempts in-progress pause stops without duplicating15 frames; shutdown still meets20ms',dict(pending=pending,received=a.first_request_at))
    # Old-boot receipt must not obstruct a new boot's discovery/telemetry.
    b=VirtualBus(h,p,stop_qualified=True,boot=2);wire=encode(LEASE,1,bytes([2,0])+int(11000).to_bytes(2,'little')+struct.pack('<II',1,999))
    b.schedule('host',wire,0);b.advance(5000)
    ok(any(src=='body' for _,src,_ in b.trace) and not stops(b),'previous boot receipt is ignored rather than blocking reboot discovery')
    b,o,a,jobs=setup(stop_qualified=True);drive(b,o,a,100000);h.fx_event_limit();h.fx_pause();drive(b,o,a,140000)
    ok(h.fx_lease_status()==5 and o.body_lost and not o.motion_ready and not h.fx_ack() and not h.fx_kill(),'event counter exhaustion latches fault instead of wrapping to a reused pause identity')
    print('starting pause phase sweep',flush=True);sweep=[]
    for delay in [100,400]:
        for phase in range(0,8000,100):
            b,o,a,jobs=setup(stop_qualified=True,servo_delay=delay);drive(b,o,a,80000+phase,motion=True);at=b.now;h.fx_pause();drive(b,o,a,at+30000,motion=True)
            reports=[(t,d) for t,src,d in b.trace if src=='body' and Parser().feed(d)[0]['kind']==UNLOAD_REPORT]
            received=next((x['at'] for x in o.completed if x['job']=='state' and x['value'] and x['value']['kind']==UNLOAD_REPORT),None)
            sweep.append(dict(delay_us=delay,phase_us=phase,latency_us=None if received is None else received-at,stops=len(stops(b)),event=a.stop_epoch,paused=o.paused,collisions=len(b.collisions)))
        print('pause sweep',delay,'done',flush=True)
    ok(all(x['stops']==15 and x['event']==1 and x['paused'] and x['latency_us'] is not None and x['latency_us']<=20000 and not x['collisions'] for x in sweep),'pause event -> all15 stops -> host inhibition across all160 model phases',dict(cases=len(sweep),max_us=max(x['latency_us'] or 999999 for x in sweep)))
    result=dict(checks=checks,passed=sum(x['passed'] for x in checks),total=len(checks),phase_sweep=sweep,
        scope='Original debounced key/UV C, native stop lease code and actual UBTECH constructor, modeled timings/ADC/IRQs. No physical motion/torque, target scheduling or real OS action. Full-system pass remains false.')
    (ROOT/'results/pause.json').write_text(json.dumps(result,ensure_ascii=False,indent=2));print('RESULT',result['passed'],result['total']);return int(result['passed']!=result['total'])
if __name__=='__main__':raise SystemExit(main())
