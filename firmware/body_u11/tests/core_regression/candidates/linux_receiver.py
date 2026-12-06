"""Offline inherited-FD v2 receiver; no port open, motion, ACK or OS action."""
from pathlib import Path
import argparse,json,os,select,sys,time
from hostwire import Parser,STATE,UNLOAD_REPORT,BODY,HOST,power_state,unload_report
from sensor_receiver import decode

def main():
    parser=argparse.ArgumentParser();parser.add_argument('--fd',type=int,required=True);parser.add_argument('--frames',type=int,default=1)
    args=parser.parse_args();wire=Parser();count=0;deadline=time.monotonic()+5
    while count<args.frames and time.monotonic()<deadline:
        if not select.select([args.fd],[],[],.1)[0]:continue
        data=os.read(args.fd,4096)
        if not data:break
        for frame in wire.feed(data):
            if frame['src']!=BODY or frame['dst']!=HOST:continue
            try:
                if frame['kind']==STATE:
                    sensor=decode(frame['payload'][:64]);power=power_state(frame['payload'][64:])
                    if sensor['boot']!=power['boot']:raise ValueError('boot')
                elif frame['kind']==UNLOAD_REPORT:sensor=None;power=unload_report(frame['payload'])
                else:continue
            except ValueError:continue
            power.pop('token',None)
            print(json.dumps(dict(kind=frame['kind'],sequence=frame['seq'],sensor=sensor,power=power,transport_freshness_qualified=False)),flush=True)
            count+=1
    return int(count<args.frames)
if __name__=='__main__':raise SystemExit(main())
