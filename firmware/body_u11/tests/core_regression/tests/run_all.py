from pathlib import Path
import subprocess,sys,json,time
ROOT=Path(__file__).resolve().parents[1]
rows=[]
for name in ['run_unload','run_pause','run_codec','run_faults','run_pinmux','run_linux_pty','measure_arm','run_native_fuzz']:
    start=time.monotonic()
    with (ROOT/'logs'/(name+'_final.log')).open('w') as log:
        result=subprocess.run([sys.executable,'-B',str(ROOT/'tests'/(name+'.py'))],stdout=log,stderr=subprocess.STDOUT,timeout=240)
    rows.append(dict(test=name,exit_code=result.returncode,seconds=round(time.monotonic()-start,3),log='logs/'+name+'_final.log'))
    print(name,result.returncode,flush=True)
(ROOT/'results/execution.json').write_text(json.dumps(dict(commands=rows,all_commands_exit_zero=all(x['exit_code']==0 for x in rows),full_function_pass=False),indent=2))
raise SystemExit(any(x['exit_code'] for x in rows))
