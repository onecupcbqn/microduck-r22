from pathlib import Path
import json,os,subprocess,sys,tempfile
source = Path(sys.argv[1]).resolve()
out = Path(sys.argv[2]).resolve()
out.mkdir(exist_ok=True,parents=True)
cc=['cc','-std=c11','-O2','-Wall','-Wextra','-Werror','-ffunction-sections','-fdata-sections','-Icore','-Iinclude','-Wl,--gc-sections']
def run(cmd,cwd=source):
 r=subprocess.run(cmd,cwd=cwd,capture_output=True,text=True)
 if r.returncode: raise RuntimeError((cmd,r.stderr,r.stdout))
 return (r.stdout+r.stderr).strip()
sets=[('keys-and-power','test_lifecycle.c',['-DBODY_LIFECYCLE','-DBODY_REQUIRE_LEASE'],['hub','lease','power_control','button_control','prefab_uv','uv_shutdown','shutdown_bus','body_sensor','link','fixed_math']),
 ('journal-cuts','test_boot_setting.c',['-DBODY_LIFECYCLE'],['boot_store','boot_native','shutdown_bus']),
 ('legacy-journal','test_boot_equivalence.c',[],['boot_store','boot_native','shutdown_bus']),
 ('imu','test_imu_pairing.c',[],['body_sensor','fixed_math']),
 ('feedback','test_voltage_feedback.c',[],['voltage_control','fixed_math'])]
report={}
with tempfile.TemporaryDirectory() as temp:
 for target,name,flags,cores in sets:
  binary=Path(temp)/target
  run([*cc,*flags,'tests/'+name,*['core/'+f+'.c' for f in cores],'-o',binary])
  report[target]=run([binary])
report['pi-owner-with-mcu-cores']=run(['sh','build.sh','test'],source/'host/lifecycle')
(out/'regressions.json').write_text(json.dumps(report,ensure_ascii=False,indent=2)+'\n')
print(json.dumps(report,ensure_ascii=False,indent=2))
