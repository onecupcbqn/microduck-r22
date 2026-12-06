from support import *
from owner import Owner
from application import Application
from hostwire import Parser,STATE,UNLOAD_REPORT
import os,pty,tty
h,u=libraries();p=Protocol(u);b=VirtualBus(h,p,stop_qualified=True);o=Owner(b,p,reply_window_qualified=True);a=Application(o,lambda _:True)
for t in range(0,100001,100):o.tick(t);a.consume()
b.request()
for t in range(100100,140001,100):o.tick(t);a.consume()
frames=[wire for _,src,wire in b.trace if src=='body']
normal=[wire for wire in frames if Parser().feed(wire)[0]['kind']==STATE][-1]
report=[wire for wire in frames if Parser().feed(wire)[0]['kind']==UNLOAD_REPORT][0]
master,slave=pty.openpty();tty.setraw(slave)
cmd=[sys.executable,'-B',str(ROOT/'candidates/linux_receiver.py'),'--fd',str(slave),'--frames','2']
child=subprocess.Popen(cmd,pass_fds=(slave,),stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
try:
    data=b'noise'+normal+report
    for start in range(0,len(data),7):os.write(master,data[start:start+7])
    output,errors=child.communicate(timeout=8)
finally:os.close(master);os.close(slave)
rows=[json.loads(line) for line in output.splitlines()]
assert child.returncode==0 and len(rows)==2 and rows[0]['sensor']['imu_valid'] and rows[0]['sensor']['battery_valid']
assert abs(rows[0]['sensor']['current_a_nominal']-1)<0.002 and abs(rows[0]['sensor']['board_temp_c_nominal']-25)<0.03
assert rows[1]['power']['unload']['transaction_acks_complete'] and not rows[1]['power']['unload']['physical_unload_qualified']
assert all(not row['transport_freshness_qualified'] and 'token' not in row['power'] for row in rows)
result=dict(exit_code=child.returncode,rows=rows,wire_lengths=[len(normal),len(report)],fragment_bytes=7,command=cmd,scope='actual Linux kernel PTY into executable v2 decoder; actual C status/report from modeled sensor/ADC/servos. No physical UART, robotd/ROS, OS action or torque evidence.')
(ROOT/'results/linux_pty.json').write_text(json.dumps(result,indent=2));print(json.dumps(result))
