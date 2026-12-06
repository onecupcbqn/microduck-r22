"""Candidate Linux-side decoder for body sensor payload, not installed in robotd/ROS.
No voltage-to-SOC mapping: percentage remains unknown without a battery model.
"""
import binascii, math, struct

class InvalidTelemetry(ValueError):pass

def decode(data):
    if len(data)!=64:raise InvalidTelemetry('length')
    if (data[:2]!=b'MB' or data[2] not in (1,2)) or data[3]&~7:raise InvalidTelemetry('schema')
    if binascii.crc_hqx(data[:62],0xffff)!=int.from_bytes(data[62:],'little'):raise InvalidTelemetry('CRC16')
    if (any(data[51:62]) if data[2]==1 else data[51]!=0 or any(data[58:62])) or data[48:50]!=b'\x00\x02':raise InvalidTelemetry('configuration/reserved')
    boot,seq,at,age,adc_seq,adc_at,adc_age=struct.unpack_from('<7I',data,4)
    if not boot:raise InvalidTelemetry('boot identity')
    bat,servo=struct.unpack_from('<HH',data,32)
    a=struct.unpack_from('<3h',data,36);g=struct.unpack_from('<3h',data,42)
    current_a = temperature_c = None
    if data[2] == 2:
        current, ntc, vdda = struct.unpack_from('<3H', data, 52)
        if current>4095 or ntc>4095 or not 2500<=vdda<=3600:
            raise InvalidTelemetry('analog channel range')
        if (data[3]&6)==6 and adc_age<=100:
            # INA180A1 (20 V/V), 10 milliohm shunt; forward load current only.
            if 0 < current < 4095:
                current_a = current*vdda/(4095*200.0)
            if 0 < ntc < 4095:
                # R20 and RT1 nominally 10k, NTC B25/85 nominal 3380 K.
                temperature_c = 1/(1/298.15 + math.log(ntc/(4095-ntc))/3380)-273.15
    return dict(current_a_nominal=current_a,board_temp_c_nominal=temperature_c,boot=boot,seq=seq,at=at,age=age,adc_seq=adc_seq,adc_at=adc_at,adc_age=adc_age,
        imu_valid=bool(data[3]&1) and age<=50,battery_valid=(data[3]&6)==6 and adc_age<=100,
        battery_mv=bat,servo_mv=servo,accel_ms2=[x/10920*9.80665 for x in a],
        gyro_rad_s=[math.radians(x/65.536) for x in g],fault=data[50],soc_percent=None)

class Receiver:
    def __init__(self):
        self.value=None;self.received=None;self.retired_boots=set()
        self.deadlines={}
    def ingest(self,data,now):
        v=decode(data)
        if v['boot'] in self.retired_boots:raise InvalidTelemetry('retired boot')
        if self.value:
            if v['boot']==self.value['boot']:
                for seq in ('seq','adc_seq'):
                    d=(v[seq]-self.value[seq])&0xffffffff
                    if d>=0x80000000:raise InvalidTelemetry('out of order')
                for at in ('at','adc_at'):
                    if (v[at]-self.value[at])&0xffffffff>=0x80000000:raise InvalidTelemetry('timestamp rollback')
                # Transport liveness must never refresh sample freshness.
                if v['seq']==self.value['seq'] and v['adc_seq']==self.value['adc_seq']:
                    if v['age']<self.value['age'] or v['adc_age']<self.value['adc_age']:raise InvalidTelemetry('age rollback')
            else:self.retired_boots.add(self.value['boot'])
        for seq,age,valid,limit in [('seq','age','imu_valid',50),('adc_seq','adc_age','battery_valid',100)]:
            deadline=now+(limit-v[age])/1000
            if self.value and v['boot']==self.value['boot'] and v[seq]==self.value[seq]:
                deadline=min(deadline,self.deadlines[seq])
                v[valid]=v[valid] and self.value[valid]
            self.deadlines[seq]=deadline
        self.value=v;self.received=now
        return self.current(now)
    def current(self,now):
        if not self.value:return None
        v=dict(self.value)
        elapsed=max(0,(now-self.received)*1000)
        v['age']=max(v['age']+elapsed,50-(self.deadlines['seq']-now)*1000,0)
        v['adc_age']=max(v['adc_age']+elapsed,100-(self.deadlines['adc_seq']-now)*1000,0)
        v['imu_valid']=v['imu_valid'] and now<=self.deadlines['seq']
        v['battery_valid']=v['battery_valid'] and now<=self.deadlines['adc_seq']
        if not v['battery_valid']:
            v['current_a_nominal']=v['board_temp_c_nominal']=None
        return v
