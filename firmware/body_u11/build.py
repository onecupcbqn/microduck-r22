from pathlib import Path
import json,re,subprocess,sys,hashlib,argparse

ROOT=Path(__file__).resolve().parent
parser=argparse.ArgumentParser();parser.add_argument('--mcu',choices=('C011F4','C011F6'),default='C011F4');parser.add_argument('--bench',action='store_true',help='SWD ADC/IMU first-board diagnostic')
parser.add_argument('--bench-rails',action='store_true',help='F4 BENCH with read-only ADC responses over the shared BUS')
parser.add_argument('--lifecycle',action='store_true',help='full power lifecycle with passive commissioning support')
args=parser.parse_args()
if args.lifecycle and (args.bench or args.bench_rails or args.mcu!='C011F4'):
    parser.error('--lifecycle uses the C011F4 full application exclusively')
if args.bench_rails and (args.bench or args.mcu!='C011F4'):
    parser.error('--bench-rails is a separate C011F4 profile')
bench=args.bench or args.bench_rails
suffix='_LIFECYCLE' if args.lifecycle else '_BENCH_RAILS' if args.bench_rails else '_BENCH' if args.bench else ''
flash_kb=16 if args.mcu=='C011F4' else 32
OUT=ROOT/'build'/(args.mcu+suffix);OUT.mkdir(parents=True,exist_ok=True)
core=['body_sensor','hub','boot_store','power_control','shutdown_bus','uv_shutdown','prefab_uv','button_control','voltage_control','link','lease','c011_pinmux','fixed_math','boot_native']
sources=[ROOT/'core'/(n+'.c') for n in core]+sorted((ROOT/'src').glob('*.c'))+[ROOT/'src/udiv.S']
image='body_'+args.mcu+(suffix or '_UNQUALIFIED')
if bench:
    sources=[p for p in sources if p.name in ('board.c','startup.c','minic.c','body_sensor.c','c011_pinmux.c','fixed_math.c')]+[ROOT/'bench/main.c']
if args.bench_rails:
    sources += [ROOT/'bench/rail_feedback.c',ROOT/'core/link.c',ROOT/'core/shutdown_bus.c']
flags=['-mcpu=cortex-m0plus','-mthumb','-Os','-g3','-flto','-ffreestanding','-fno-builtin','-ffunction-sections','-fdata-sections',
       '-fno-unwind-tables','-fno-asynchronous-unwind-tables','-fstack-usage','-std=c11','-Wall','-Wextra','-Werror','-I/usr/include/newlib']
flags+=['-I'+str(ROOT/d) for d in ('core','vendor','include')]
flags+=['-DBOARD_FLASH_KB='+str(flash_kb)]
flags+=['-DBODY_REQUIRE_LEASE=1','-fshort-enums','-fbuiltin','-fno-inline-small-functions']
lifecycle_size_flags=['-fno-tree-loop-distribute-patterns','-fno-tree-dominator-opts'] if args.lifecycle else []
if args.lifecycle: flags+=['-DBODY_LIFECYCLE=1',*lifecycle_size_flags]
if args.bench_rails: flags+=['-DBENCH_RAILS']
linker='bench/rails_f4.ld' if args.bench_rails else 'stm32'+args.mcu.lower()+'.ld'
for name in ['size_report.json', 'compile_failure.log', 'link.log', *[image+'.'+e for e in ('elf','hex','bin')]]:
    (OUT/name).unlink(missing_ok=True)
commands=[];objects=[]
for i,s in enumerate(sources):
    obj=OUT/(str(i)+'_'+s.stem+'.o')
    unit_flags=flags+(['-fno-builtin','-fno-lto','-fno-tree-loop-distribute-patterns'] if s.name=='minic.c' else [])
    cmd=['arm-none-eabi-gcc',*unit_flags,'-c',str(s),'-o',str(obj)];commands.append(cmd)
    r=subprocess.run(cmd,capture_output=True,text=True)
    if r.returncode:
        (OUT/'compile_failure.log').write_text(r.stderr);print(r.stderr);sys.exit(r.returncode)
    objects.append(str(obj))
elf=OUT/(image+'.elf')
cmd=['arm-none-eabi-gcc','-mcpu=cortex-m0plus','-mthumb','-Os','-flto','-fstack-usage','-fcallgraph-info=su','-nostdlib','-Wl,--gc-sections',
     '-Wl,--fatal-warnings','-Wl,-Map='+str(OUT/'firmware.map'),'-T'+str(ROOT/linker),*objects,'-lgcc','-o',str(elf)]
if args.bench_rails: cmd.insert(1,'-fdata-sections')
cmd[1:1]=lifecycle_size_flags
commands.append(cmd);r=subprocess.run(cmd,capture_output=True,text=True)
(OUT/'commands.json').write_text(json.dumps(commands,indent=2));(OUT/'link.log').write_text(r.stdout+r.stderr)
if r.returncode:
    print(r.stdout+r.stderr);sys.exit(r.returncode)
size=subprocess.check_output(['arm-none-eabi-size','-A',str(elf)],text=True)
sections={m.group(1):int(m.group(2)) for m in re.finditer(r'^(\.\S+)\s+(\d+)\s+',size,re.M)}
flash=sum(sections.get(n,0) for n in ('.isr_vector','.text','.data'))
ram=sum(sections.get(n,0) for n in ('.data','.bss'))
assert flash<=(flash_kb*1024-4096) and ram<=4096
for fmt,ext in [('ihex','hex'),('binary','bin')]:
    subprocess.run(['arm-none-eabi-objcopy','-O',fmt,str(elf),str(elf.with_suffix('.'+ext))],check=True)
if args.lifecycle:
    import struct
    nm=subprocess.check_output(['arm-none-eabi-nm','-n',str(elf)],text=True)
    cfg_addr=int(re.search(r'^([a-fA-F0-9]+) [A-Za-z] target_config$',nm,re.M).group(1),16)
    cfg_offset=cfg_addr-0x08000000
    data=elf.with_suffix('.bin').read_bytes()
    reply,=struct.unpack_from('<H',data,cfg_offset+64)
    ids=list(data[cfg_offset+66:cfg_offset+81])
    roster=[i for i in ids if i]
    if not (100<=reply<=6000 and roster and ids==roster+[0]*(15-len(roster))
            and max(roster)<=240 and len(set(roster))==len(roster)):
        raise ValueError('Invalid linked native servo roster or reply window')
report={'compiler':subprocess.check_output(['arm-none-eabi-gcc','--version'],text=True).splitlines()[0],
        'profile':('full lifecycle / two-servo commissioning' if args.lifecycle else 'bench ADC/IMU via SWD + read-only ADC BUS' if args.bench_rails else 'bench ADC/IMU via SWD' if args.bench else 'application candidate'),'mcu':args.mcu,'flash_application':flash,'reserved_boot_journal':4096,'flash_remaining':flash_kb*1024-4096-flash,
        'ram_static':ram,'stack_reserved':2048,'ram_remaining':6144-2048-ram,
        'sections':sections,'qualification':'UNQUALIFIED: actual target link only; no hardware execution or full functional acceptance',
        'config_default':'uses build-time target_qualifications; default commissioning reads nominal rails and keys; PWM and FINAL cut unqualified' if args.lifecycle else 'addressed ADC reads only; no boost, servo, power or journal commands' if args.bench_rails else 'ADC/PWM/stop/kernel qualifications all false; default image does not enable shared UART TX or power control',
        'outputs':{p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in [elf,elf.with_suffix('.hex'),elf.with_suffix('.bin')]}}
(OUT/'size_report.json').write_text(json.dumps(report,indent=2));print(json.dumps(report,indent=2))
