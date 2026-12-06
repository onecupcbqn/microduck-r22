"""Linux-side body consumer candidate; injected shutdown service, no OS command.
The actual robotd/ROS wiring and qualified final hook remain separate work.
"""
import secrets
from hostwire import READY,ACK,encode,ready,shutdown,power_state,unload_report,UNLOAD_REPORT
from owner import Job
from sensor_receiver import Receiver,decode

class Application:
    def __init__(self,owner,accept_shutdown,token_factory=lambda:secrets.token_bytes(16)):
        self.owner=owner;self.accept_shutdown=accept_shutdown;self.token_factory=token_factory
        self.sensor=Receiver();self.session=None;self.token=None;self.requested=False;self.accepted=False;self.first_request_at=None
        self.retired_boots=set();self.boot=None;self.bad_states=0;self.power=None
        self.stop_epoch=0;self.stop_ok=True
    def consume(self):
        events=self.owner.states;self.owner.states=[]
        for at,frame in events:
            p=frame['payload']
            try:
                if frame['kind']==UNLOAD_REPORT:
                    state=unload_report(p)
                    if state['boot'] in self.retired_boots:raise ValueError('retired boot')
                else:
                    state=power_state(p[64:]);decoded=decode(p[:64])
                    if state['boot']!=decoded['boot'] or state['boot'] in self.retired_boots:raise ValueError('boot mismatch/replay')
                    self.sensor.ingest(p[:64],frame['observation_us']/1000000)
            except ValueError:self.bad_states+=1;continue
            changed=self.boot is not None and self.boot!=state['boot']
            if changed:
                self.retired_boots.add(self.boot);self.owner.set_paused(True)
                self.stop_epoch=0;self.stop_ok=True;self.owner.stop_seen=0
            self.boot=state['boot']
            self.owner.body_boot=self.boot
            event=state.get('unload')
            if event:
                if event['event_id']<self.stop_epoch:self.bad_states+=1;continue
                if event['event_id']!=self.stop_epoch:
                    self.owner.set_paused(True) # clear targets even if MCU resumed before host saw pause
                    self.stop_epoch=event['event_id']
                self.stop_ok=event['transaction_acks_complete'];self.owner.stop_seen=self.stop_epoch
            self.power=state
            self.owner.body_lost=False
            blocked=state['pm_state']!=1 or not self.stop_ok or self.owner.shutting
            self.owner.set_paused(blocked);self.owner.motion_ready=not blocked
            if not state['pending']:continue
            if not state['session']:self.bad_states+=1;continue
            self.owner.enter_shutdown()
            identity=(state['boot'],state['session'])
            if identity!=self.session:
                self.session=identity;self.token=self.token_factory();self.requested=False;self.accepted=False
                self.first_request_at=at
            if not self.requested:
                self.requested=True;self.accepted=bool(self.accept_shutdown(identity))
            if not state.get('unload',{}).get('transaction_acks_complete',False):continue
            if not state['armed']:
                self.owner.submit(Job('ready',encode(READY,0,ready(*identity,self.token)),priority=0))
            elif state['token']==self.token and self.accepted and not state['acked']:
                self.owner.submit(Job('ack',encode(ACK,0,shutdown(1,state['session'],self.token)),priority=0))
