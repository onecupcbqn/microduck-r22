"""Reset from the delivered vector table with a narrow ADC/clock register fixture."""
import json, struct, subprocess, sys
from pathlib import Path
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_MCLASS, UC_MODE_THUMB, UC_HOOK_MEM_WRITE, UC_HOOK_MEM_READ
from unicorn.arm_const import UC_ARM_REG_SP
root=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root/'commissioning'))
from first_epoch import first_header

def run(profile, flash_kb, calibrated=False, provisioned=False):
    folder='C011F4_BENCH' if profile=='BENCH' else 'C011F4'
    elf=root/'build'/folder/f'body_C011F4_{profile}.elf'
    syms={s[2]:int(s[0],16) for line in subprocess.check_output(['arm-none-eabi-nm','-n',elf],text=True).splitlines() if len(s:=line.split())==3}
    binary=elf.with_suffix('.bin').read_bytes()
    stack,start=struct.unpack_from('<2I',binary)
    assert stack==0x20001800 and start&1 and len(binary)<=12288
    m=Uc(UC_ARCH_ARM,UC_MODE_THUMB|UC_MODE_MCLASS)
    for at,size in [(0x08000000,0x4000),(0x1fff7000,4096),(0x20000000,8192),(0x40000000,0x30000),(0x50000000,0x2000),(0xe000e000,0x2000)]:
        m.mem_map(at,size)
    m.mem_write(0x08000000,binary+b'\xff'*(0x4000-len(binary)))
    def wr(at,x,size=4):m.mem_write(at,x.to_bytes(size,'little'))
    def rd(at,size=4):return int.from_bytes(m.mem_read(at,size),'little')
    wr(0x1fff75a0,flash_kb,2);wr(0x40021000,0x500)
    journal=b'\xff'*4096
    if calibrated:
        # In-memory test fixture only. The disk image retains zero qualifications.
        wr(syms['target_qualifications'],1)
    if provisioned:
        journal=first_header(journal)+journal[16:]
        m.mem_write(0x8003000,journal)
    diag=syms['board_diag'];seen=[];power=[];tick=0;samples=[1610,1490,248,2048,1490]
    def read(uc,access,at,size,value,user):
        nonlocal tick
        if at==0x40000424:
            tick+=1;wr(at,tick&65535)
        elif at==0x40012408:wr(at,rd(at)&~(1<<31))
        elif at==0x40012400:wr(at,(1<<13)|5)
        elif at==0x40012440:wr(at,samples[(len(seen)-1)%5])
        elif at==0x40022010:wr(at,0)  # flash operation succeeded
    def write(uc,access,at,size,value,user):
        if at==0x50000018 and value & ((1<<4)|(1<<7)|(1<<8)):power.append((at,value))
        if (at==0x40013800 and value&1) or 0x8003000<=at<0x8004000:power.append((at,value))
        if at==0x40012428:seen.append(value)
        if (profile=='BENCH' and flash_kb==16 and at==syms.get('bench_adc_seq') and value) or len(seen)>=(5 if provisioned else 10) or (at==diag and value==1):
            uc.emu_stop()
    m.hook_add(UC_HOOK_MEM_READ,read);m.hook_add(UC_HOOK_MEM_WRITE,write)
    m.reg_write(UC_ARM_REG_SP,stack);m.emu_start(start,0,count=250000)
    if provisioned:
        assert [at for at,x in power]==[0x8003010,0x8003014,0x40013800],power
        journal=journal[:16]+bytes(8)+journal[24:]
    else:
        assert not power
    assert bytes(m.mem_read(0x8003000,4096))==journal
    if flash_kb!=16:assert rd(diag)==1 and not seen
    else:
        assert seen[:5]==[1,2,4,64,1024],(hex(rd(diag)),seen)
        assert rd(diag)==(0 if profile=='BENCH' or provisioned else 0x101 if calibrated else 0x200)
    return dict(image=profile,flash_kb=flash_kb,fixture_bat=calibrated,fixture_journal=provisioned,adc_select=seen[:5],diag=rd(diag),drive_writes=power)
rows=[run(p,n) for p in ('BENCH','UNQUALIFIED') for n in (16,32)]
rows.extend(run('UNQUALIFIED',16,True,provisioned) for provisioned in (False,True))
(root/'docs/cold_start.json').write_text(json.dumps(rows,indent=2));print(rows)
