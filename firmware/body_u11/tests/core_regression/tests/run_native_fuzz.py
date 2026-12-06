from support import *
commands=json.loads((ROOT/'results/build_commands.json').read_text())
compiled=[x for x in commands if x[0]=='gcc' and '-c' in x]
includes=[x for x in compiled[0] if x.startswith('-I')]
sources=[x[x.index('-c')+1] for x in compiled]
cmd=['gcc','-std=c11','-O1','-g','-Wall','-Wextra','-Werror','-Wno-int-to-pointer-cast','-DBODY_REQUIRE_LEASE=1','-fshort-enums','-DC011_HOST_TEST','-I'+str(ROOT/'inputs/vendor'),'-fsanitize=address,undefined','-fno-omit-frame-pointer',*includes,*sources,str(ROOT/'candidates/c011_pinmux.c'),str(ROOT/'tests/pinmux_fixture.c'),str(ROOT/'tests/native_fuzz.c'),'-o',str(ROOT/'build/native_fuzz')]
q=subprocess.run(cmd,capture_output=True,text=True)
if q.returncode:raise RuntimeError(q.stderr)
q=subprocess.run([str(ROOT/'build/native_fuzz')],capture_output=True,text=True)
result=dict(exit_code=q.returncode,command=cmd,output=q.stdout+q.stderr,scope='ASan/UBSan C lease/controller reset/wrap and random RX execution; callback/UART timing and ADC registers modeled. No physical qualification.')
(ROOT/'results/native_fuzz.json').write_text(json.dumps(result,indent=2));print(result['output']);raise SystemExit(q.returncode)
