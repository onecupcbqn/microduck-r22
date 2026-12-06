from support import ROOT,OLD,PRE
from pathlib import Path
import subprocess,json,re
b=ROOT/'build/arm';b.mkdir(parents=True,exist_ok=True)
files=[PRE/'candidates'/n for n in ['body_sensor.c','hub.c','boot_store.c']]+[
 OLD/'R22_power_control/power_control.c',OLD/'R22_shutdown_bus/shutdown_bus.c',
 OLD/'R22_uv_shutdown/uv_shutdown.c',OLD/'R22_prefab_policy/prefab_uv.c',OLD/'R22_button_control/button_control.c',
 OLD/'R22_voltage_control/voltage_control.c',ROOT/'candidates/link.c',ROOT/'candidates/lease.c',ROOT/'candidates/c011_pinmux.c',ROOT/'tests/core_resource.c']
files=[ROOT/'candidates'/f.name if f.suffix=='.c' and f.name!='core_resource.c' else f for f in files]+[ROOT/'candidates/fixed_math.c']
flags=['-DBODY_REQUIRE_LEASE=1','-fshort-enums','-mcpu=cortex-m0plus','-mthumb','-Os','-ffreestanding','-fno-builtin','-ffunction-sections','-fdata-sections',
 '-fno-unwind-tables','-fno-asynchronous-unwind-tables','-fstack-usage','-std=c11','-Wall','-Wextra','-Werror',
 '-I/usr/include/newlib','-I'+str(ROOT/'candidates'),'-I'+str(PRE/'candidates'),'-I'+str(ROOT/'inputs/vendor')]+['-I'+str(OLD/p) for p in ['R22_power_control','R22_shutdown_bus','R22_uv_shutdown','R22_prefab_policy','R22_button_control','R22_voltage_control']]
objects=[];commands=[]
for i,p in enumerate(files):
 obj=b/f'core{i}.o';cmd=['arm-none-eabi-gcc',*flags,'-c',str(p),'-o',str(obj)]
 q=subprocess.run(cmd,capture_output=True,text=True);commands.append(cmd)
 if q.returncode:raise RuntimeError(q.stderr)
 objects.append(obj)
elf=b/'core_resource_probe.elf'
cmd=['arm-none-eabi-gcc','-mcpu=cortex-m0plus','-mthumb','-nostdlib','-Wl,--gc-sections','-Wl,--noinhibit-exec','-Wl,-Map='+str(b/'core.map'),'-T'+str(ROOT/'tests/core_resource.ld'),*[str(p) for p in objects],'-lgcc','-o',str(elf)]
q=subprocess.run(cmd,capture_output=True,text=True);commands.append(cmd)
(ROOT/'logs/arm_link.log').write_text(q.stdout+q.stderr)
if q.returncode and not elf.exists():raise RuntimeError(q.stderr)
report=subprocess.check_output(['arm-none-eabi-size','-A',str(elf)],text=True)
(ROOT/'logs/arm_size.log').write_text(report)
sections={}
for line in report.splitlines():
 m=re.match(r'(\.\S+)\s+(\d+)\s+',line)
 if m:sections[m[1]]=int(m[2])
stack=[]
for p in b.glob('*.su'):
 for line in p.read_text().splitlines():
  pieces=line.split('\t')
  if len(pieces)>=3:stack.append(dict(function=pieces[0],bytes=int(pieces[1]),kind=pieces[2]))
result=dict(target='Cortex-M0+ Thumb, 16KiB Flash/6KiB SRAM envelope',sections=sections,
 link_exit_code=q.returncode,
 flash_core_bytes=sections.get('.text',0)+sections.get('.data',0),reserved_nvm_bytes=4096,
 core_data_bytes=sections.get('.data',0)+sections.get('.bss',0),reserved_stack_bytes=2048,
 stack_usage=stack,commands=commands,
 scope='Freestanding resource probe with pause-event lease and real vendor-header GPIO/mux candidate retained; 256 timestamped-byte RX slots and full TX included. Pinmux entry is deliberately unqualified, Flash/sensor stubs refuse. No actual clocks/UART/ADC/IRQ/Flash/startup, stack-chain or physical qualification. Link failure is reported, never converted to valid firmware.')
result['fits_flash']=result['flash_core_bytes']+4096<=16384
result['fits_ram']=result['core_data_bytes']+2048<=6144
(ROOT/'results/arm_resource.json').write_text(json.dumps(result,ensure_ascii=False,indent=2));print(report);print('fits_flash',result['fits_flash'],'fits_ram',result['fits_ram'],'real HAL/image remains unimplemented')
