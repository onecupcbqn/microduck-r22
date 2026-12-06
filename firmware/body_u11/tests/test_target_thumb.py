"""Run linked F4 Thumb instructions. Register values/interrupt arrivals are injected."""
import json, random, struct, subprocess
from pathlib import Path
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS, UcError
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_SP, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_PC

root=Path(__file__).resolve().parents[1]
elf=root/'build/C011F4/body_C011F4_UNQUALIFIED.elf'
syms={s[2]:int(s[0],16) for line in subprocess.check_output(['arm-none-eabi-nm','-n',elf],text=True).splitlines() if len(s:=line.split())==3}
m=Uc(UC_ARCH_ARM,UC_MODE_THUMB|UC_MODE_MCLASS)
for base,size in [(0x8000000,0x4000),(0x20000000,0x2000),(0x40000000,0x20000),(0x50000000,0x1000)]:
    m.mem_map(base,size)
m.mem_write(0x8000000,elf.with_suffix('.bin').read_bytes())
end=0x8003f00
def call(fn):
    m.reg_write(UC_ARM_REG_LR,end|1);m.reg_write(UC_ARM_REG_SP,0x20001800)
    m.emu_start(syms[fn]|1,end,count=1500)
    assert m.reg_read(UC_ARM_REG_PC)==end
def wr(at,val,size=4):m.mem_write(at,val.to_bytes(size,'little'))
def rd(at,size=4):return int.from_bytes(m.mem_read(at,size),'little')
def div(n,d):
    m.reg_write(UC_ARM_REG_R0,n);m.reg_write(UC_ARM_REG_R1,d);call('__aeabi_uidivmod')
    assert (m.reg_read(UC_ARM_REG_R0),m.reg_read(UC_ARM_REG_R1))==divmod(n,d)
rng=random.Random(11)
pairs=[(n,d) for n in (0,1,2,32767,65535,0x7fffffff,0xffffffff) for d in (1,2,3,32768,65535,0x80000000,0xffffffff)]
pairs += [(rng.getrandbits(32),rng.randint(1,0xffffffff)) for _ in range(1500)]
pairs += [(rng.getrandbits(32),rng.randint(1,4095)) for _ in range(1500)]
for n,d in pairs:div(n,d)
assert syms['__aeabi_uidiv']==syms['__aeabi_uidivmod']
uart=0x40013800;timer=0x40000400;release=0x50000018
for start,deadline,result in [(120,1000,3),(65520,450,3),(65000,65040,4),(1001,1000,4)]:
    wr(syms['tx_state'],1,1);wr(syms['tx_deadline'],deadline,2)
    wr(uart,1<<6);wr(uart+0x1c,1<<6);wr(timer+0x24,start);wr(timer+0xc,1);wr(release,0)
    call('USART1_IRQHandler')
    if result==3:
        assert rd(syms['tx_state'],1)==2 and rd(timer+0x34)==(start+50)&65535
        assert rd(release)==0
        wr(timer+0x10,2);call('TIM3_IRQHandler')
    assert rd(release)==1<<24 and rd(syms['tx_state'],1)==result
wr(syms['tx_state'],1,1);wr(timer+0xc,3);wr(timer+0x10,2);wr(release,0)
call('TIM3_IRQHandler')
assert rd(syms['tx_state'],1)==4 and rd(release)==1<<24
wr(syms['us_high'],65536);wr(timer+0x10,1);wr(timer+0x24,7)
call('board_us');assert m.reg_read(UC_ARM_REG_R0)==131079
r=dict(divmod_inputs=len(pairs),uart_release_cases=5,timer_wrap=1,scope='Linked M0+ instructions with injected registers. Does not reproduce electrical timing or IRQ latency.')
(root/'docs/thumb_checks.json').write_text(json.dumps(r,indent=2));print(r)
