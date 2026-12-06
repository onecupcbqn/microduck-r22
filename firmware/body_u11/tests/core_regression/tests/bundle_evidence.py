from support import ROOT,PRE,OLD,UB
from pathlib import Path
import hashlib,json,subprocess,sys,platform,difflib
from datetime import datetime,timezone
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def read(name):return json.loads((ROOT/'results'/(name+'.json')).read_text())
preserved=[]
for x in json.loads((ROOT/'evidence/predecessor_manifest.json').read_text()):
    for path in [Path(x['source']),ROOT/x['snapshot']]:preserved.append(dict(path=str(path),sha256=sha(path),expected=x['sha256'],match=sha(path)==x['sha256']))
prior=json.loads((PRE/'evidence/bundle_manifest.json').read_text())
for x in prior['inputs']:
    path=Path(x['path']);digest=sha(path);preserved.append(dict(path=str(path),sha256=digest,expected=x['sha256'],match=digest==x['sha256']))
for x in prior['artifacts']:
    if x['path'].startswith('candidates/') or x['path'] in ['tests/boot_fixture.c','tests/Arduino.h']:
        path=PRE/x['path'];digest=sha(path);preserved.append(dict(path=str(path),sha256=digest,expected=x['sha256'],match=digest==x['sha256']))
for group in prior['preserved']:
    for x in group['checks']:
        path=Path(x['path']);digest=sha(path);preserved.append(dict(path=str(path),sha256=digest,expected=x['expected'],match=digest==x['expected']))
for x in json.loads((ROOT/'evidence/predecessor_manifest.json').read_text()):
    rel=Path(x['snapshot']).relative_to('inputs');current=ROOT/rel
    if current.is_file():
        before=(ROOT/x['snapshot']).read_text();after=current.read_text()
        (ROOT/'docs'/(current.name+'.patch')).write_text(''.join(difflib.unified_diff(before.splitlines(True),after.splitlines(True),fromfile='predecessor/'+str(rel),tofile=str(rel))))
for x in json.loads((ROOT/'evidence/vendor_sources.json').read_text()):
    if 'path' in x:
        p=ROOT/x['path'];digest=sha(p);preserved.append(dict(path=str(p),sha256=digest,expected=x['sha256'],match=digest==x['sha256']))
unload=read('unload');arm=read('arm_resource')
summary=dict(scope='body6 + extension4, cloud-only pause-event/receipt and C011 pinmux candidate; UBTECH exact model unconfirmed',
    checks={n:{k:read(n)[k] for k in ['passed','total']} for n in ['unload','pause','faults','codec','pinmux']},execution=read('execution'),
    pause_phase_cases=len(read('pause')['phase_sweep']),pause_max_us=max(x['latency_us'] or 0 for x in read('pause')['phase_sweep']),
    nominal_request_phase_cases=160,nominal_max_us=max(x['latency_us'] or 0 for x in unload['phase_sweep'] if x['delay_us']<=400),
    throughput=unload['throughput'],
    resource=dict(flash_core=arm['flash_core_bytes'],flash_left=16384-4096-arm['flash_core_bytes'],ram_core=arm['core_data_bytes'],ram_left=6144-2048-arm['core_data_bytes'],nvm=4096,stack_reserve=2048),
    original_and_predecessor_preserved=all(x['match'] for x in preserved),physical_unload_qualified=False,full_function_pass=False,
    remaining=['actual servo voltage/logic/stop/timing qualification','1000us profile complete-stop and target throughput fail','real C011 startup/HAL/Flash/final image and actual clock/service-time budget','actual Linux/ROS/OS/kernel-final path','laser module8-wire/control/electrical and shared head I2C before4L fabrication','physical torque/attitude/current/temperature/SOC and remaining peripherals'])
(ROOT/'results/summary.json').write_text(json.dumps(summary,ensure_ascii=False,indent=2)+'\n')
deps=set()
for cmd in read('build_commands'):
    if '-c' in cmd:deps.add(Path(cmd[cmd.index('-c')+1]))
    for arg in cmd:
        if arg.startswith('-I'):
            folder=Path(arg[2:])
            if folder.is_dir():deps.update(folder.glob('*.h'))
deps.update([UB/'inputs/firmware/UbtechProtocol.cpp'])
deps.add(PRE/'candidates/sensor_receiver.py')
deps.update((ROOT/'inputs/vendor').glob('*.h'))
deps.add(ROOT.parent/'results/body6.xml')
files=[]
for folder in ['candidates','tests','docs','inputs','results','logs','evidence','build']:
    for path in (ROOT/folder).rglob('*'):
        if path.is_file() and '__pycache__' not in path.parts and path.name!='bundle_manifest.json' and path.name!='run_all.log':files.append(path)
files.extend(ROOT.glob('*.md'))
manifest=dict(time_utc=datetime.now(timezone.utc).isoformat(),python=sys.version,platform=platform.platform(),
    tools={name:subprocess.check_output([name,'--version'],text=True).splitlines()[0] for name in ['gcc','g++','arm-none-eabi-gcc']},
    preserved=preserved,dependencies=[dict(path=str(p),sha256=sha(p)) for p in sorted(deps)],
    artifacts=[dict(path=str(p.relative_to(ROOT)),bytes=p.stat().st_size,sha256=sha(p)) for p in sorted(set(files))],
    project_tracking=[dict(path=str(p),sha256=sha(p)) for p in sorted(ROOT.parent.glob('*')) if p.suffix in ('.md','.csv') and p.is_file()],
    limitations=['Remote origins were not re-read; frozen snapshots and local original CAD/software checked against prior hashes.',
        'Default stop/movement qualification remains false. ACK and simulated timing are not physical unloading or voltage proof.',
        'ARM ELF is a resource probe with refusing HAL stubs, not flashable firmware. v1/v2 cannot be mixed.',
        'Only logs named in execution.json describe the final run; preliminary logs/results retained under evidence are development history.'])
(ROOT/'evidence/bundle_manifest.json').write_text(json.dumps(manifest,ensure_ascii=False,indent=2)+'\n')
assert summary['original_and_predecessor_preserved']
print(json.dumps({k:summary[k] for k in ['checks','nominal_request_phase_cases','nominal_max_us','original_and_predecessor_preserved','physical_unload_qualified','full_function_pass']},ensure_ascii=False))
