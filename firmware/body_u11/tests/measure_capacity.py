from pathlib import Path
import subprocess,json,re

root=Path(__file__).resolve().parents[1]
probe=root.parent/'assurance_pause_c011_20261111/tests/core_resource.c'
ld=root.parent/'assurance_pause_c011_20261111/tests/core_resource.ld'
names=['body_sensor','hub','boot_store','power_control','shutdown_bus','uv_shutdown','prefab_uv','button_control','voltage_control','link','lease','c011_pinmux']
reports=[]
for opt,lto in [('-Os',False),('-Os',True),('-Oz',True)]:
    tag=opt[1:]+('_lto' if lto else '')
    out=root/'build'/('capacity_'+tag);out.mkdir(exist_ok=True)
    objs=[];commands=[]
    for i,source in enumerate([root/'core'/(n+'.c') for n in names]+[probe]):
        obj=out/(str(i)+'.o')
        flags=['-mcpu=cortex-m0plus','-mthumb',opt,'-ffreestanding','-fno-builtin','-ffunction-sections','-fdata-sections','-std=c11','-Wall','-Wextra','-Werror','-I/usr/include/newlib','-I'+str(root/'core'),'-I'+str(root/'vendor')]
        if lto and source!=probe:flags+=['-flto']
        cmd=['arm-none-eabi-gcc',*flags,'-c',str(source),'-o',str(obj)];commands.append(cmd)
        q=subprocess.run(cmd,capture_output=True,text=True)
        if q.returncode:raise SystemExit(q.stderr)
        objs.append(str(obj))
    elf=out/'resource_probe_NOT_FLASHABLE.elf'
    cmd=['arm-none-eabi-gcc','-mcpu=cortex-m0plus','-mthumb',opt,*(['-flto'] if lto else []),'-nostdlib','-Wl,--gc-sections','-Wl,-Map='+str(out/'probe.map'),'-T'+str(ld),*objs,'-lgcc','-o',str(elf)];commands.append(cmd)
    q=subprocess.run(cmd,capture_output=True,text=True)
    if q.returncode:raise SystemExit(q.stderr)
    size=subprocess.check_output(['arm-none-eabi-size','-A',str(elf)],text=True)
    sections={m.group(1):int(m.group(2)) for m in re.finditer(r'^(\.\S+)\s+(\d+)\s+',size,re.M)}
    n=sections.get('.text',0)+sections.get('.data',0)
    reports.append({'optimization':tag,'flash_core':n,'boot_journal':4096,'flash_left_before_drivers':16384-4096-n,'ram_static':sections.get('.bss',0)+sections.get('.data',0),'scope':'resource probe only; sensor/flash refusing stubs; probe callbacks built without LTO to avoid full-driver dead code elimination','commands':commands})
(root/'docs/capacity_initial.json').write_text(json.dumps(reports,indent=2))
print(json.dumps([{k:v for k,v in r.items() if k!='commands'} for r in reports],indent=2))
