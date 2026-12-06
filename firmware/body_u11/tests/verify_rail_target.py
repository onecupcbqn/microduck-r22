"""Check linked F4 frame TX including the actual RX/TX IRQ and OE timeout.

The emulator supplies SRAM startup state, factory ADC calibration and timer/UART
registers. It does not test physical voltages, UART levels or interrupt latency.
"""
import struct
import subprocess
import sys
from pathlib import Path
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS
from unicorn.arm_const import UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC
root=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root/'host'))
from hostwire import Parser, encode

elf=root/'build/C011F4_BENCH_RAILS/body_C011F4_BENCH_RAILS.elf'
syms={v[2]:int(v[0],16) for line in subprocess.check_output(['arm-none-eabi-nm','-n',elf],text=True).splitlines() if len(v:=line.split())==3}
old={'ticks_ms':12,'acc_irq_ms':16,'gyr_irq_ms':24,'board_diag':32,'bench_imu':76,'bench_axes':160,'bench_imu_seq':172,
     'bench_imu_valid':176,'bench_imu_fault':177,'bench_adc_seq':180,'bench_adc_failures':184}
assert all(syms[k]==0x20000000+v for k,v in old.items())
assert syms['_ebss']<=0x20001000 and len(elf.with_suffix('.bin').read_bytes())<=0x3000
m=Uc(UC_ARCH_ARM,UC_MODE_THUMB|UC_MODE_MCLASS)
for base,size in [(0x08000000,0x4000),(0x20000000,0x2000),(0x40000000,0x20000),
                  (0x50000000,0x1000),(0x1fff7000,0x1000)]:
    m.mem_map(base,size)
m.mem_write(0x08000000,elf.with_suffix('.bin').read_bytes())
end=0x08003f00
def wr(a,x,w=4):m.mem_write(a,int(x).to_bytes(w,'little'))
def rd(a,w=4):return int.from_bytes(m.mem_read(a,w),'little')
def call(func):
    m.reg_write(UC_ARM_REG_SP,0x20001800);m.reg_write(UC_ARM_REG_LR,end|1)
    m.emu_start(syms[func]|1,end,count=40000)
    assert m.reg_read(UC_ARM_REG_PC)==end
uart,tim,oe=0x40013800,0x40000400,0x50000018
def service(t):
    wr(tim+0x10,0);wr(tim+0x24,t&65535);wr(syms['us_high'],t&0xffff0000)
    call('board_service_uart')
# This is the single callback/ADC snapshot that Reset_Handler+BENCH would install.
wr(syms['parser']+132,syms['receive']|1)
wr(syms['ticks_ms'],500);wr(0x1fff756a,1500,2)
wr(syms['sample_sequence'],17)
for i,val in enumerate((1771,1234,321,2048,1364)):wr(syms['latest']+2*i,val,2)
wr(syms['latest']+12,496);wr(syms['latest']+16,1,1)
def rx_frame(frame,start):
    t=start
    for b in frame:
        wr(uart+0x1c,1<<5);wr(uart+0x24,b);wr(tim+0x10,0);wr(tim+0x24,t)
        call('USART1_IRQHandler');service(t);t+=10
    return t-10
request=encode(9,0xf3fa,struct.pack('<BBH',1,0,11000))
t=rx_frame(request,1000)
service(t+299);assert rd(oe)==0
service(t+300);assert rd(oe)==1<<8
reply=bytearray()
while rd(uart)&(1<<7):
    wr(uart+0x1c,1<<7);call('USART1_IRQHandler')
    reply.append(rd(uart+0x28,1));assert len(reply)<85
x,=Parser().feed(reply)
assert (x['src'],x['dst'],x['kind'],x['seq'])==(2,1,10,0xf3fa)
assert struct.unpack('<BBHIII6H',x['payload'])==(1,1,0,17,496,500,1771,1234,321,2048,1364,1500)
tc_at=t+300+10*len(reply)
wr(tim+0x24,tc_at);wr(tim+0x10,0);wr(uart+0x1c,1<<6);call('USART1_IRQHandler')
assert rd(tim+0x34)==tc_at+50 and rd(oe)==1<<8
wr(tim+0x10,2);wr(tim+0x24,tc_at+50);call('TIM3_IRQHandler')
assert rd(oe)==1<<24
service(tc_at+55)
t=rx_frame(request,tc_at+100);service(t+300)
assert rd(oe)==1<<24
# A later authorized reply whose TX-complete never arrives must release via TIM3.
t=rx_frame(request,15100);service(t+300);assert rd(oe)==1<<8
timeout=rd(tim+0x34);assert timeout<t+11000
wr(tim+0x24,timeout);wr(tim+0x10,2);call('TIM3_IRQHandler')
assert rd(oe)==1<<24 and rd(syms['tx_state'],1)==4
print(f'PASS: F4 Thumb reply {len(reply)} bytes, exact source/sequence/ADC, '
      '300 us turn, 50 us TC release, quiet rest of slot, forced release on timeout, '
      '11 SWD addresses preserved, Flash/RAM bounds')
