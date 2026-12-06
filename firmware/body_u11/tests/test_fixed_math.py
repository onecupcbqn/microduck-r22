from pathlib import Path
import ctypes as C,json,random,subprocess
root=Path(__file__).resolve().parents[1]
so=root/'build/fixed_math.so'
subprocess.run(['gcc','-std=c11','-O2','-shared','-fPIC','-Wall','-Wextra','-Werror',str(root/'core/fixed_math.c'),'-o',str(so)],check=True)
f=C.CDLL(str(so)).fixed_muldiv16
f.argtypes=[C.c_uint32,C.c_uint16,C.c_uint32,C.c_bool];f.restype=C.c_uint32
rng=random.Random(230011);count=0
def check(a,b,d,nearest):
    global count
    expected=(a*b+(d//2 if nearest else 0))//d
    if expected>0xffffffff:return
    actual=f(a,b,d,nearest)
    assert actual==expected,(a,b,d,nearest,actual,expected)
    count+=1
for d in [1,2,3,17,1000,8000000,14000000,90090000,110565000,0xffffffff//3]:
    for a in [0,1,d-1,d,min(0xffffffff,2*d+1),0xffffffff]:
        for b in [0,1,2,15,4094,4095,4800,60000,65535]:
            for n in (False,True):check(a,b,d,n)
for ref in [2500000,2500001,2999999,3000000,3299999,3300000,3599999,3600000]:
    for raw in range(4095):
        check(ref*122,raw,4095*22*1000,False)
        check(ref*177,raw,4095*27*1000,False)
for _ in range(100000):
    d=rng.randint(1,0xffffffff//3);check(rng.randrange(0x100000000),rng.randrange(65536),d,bool(rng.randrange(2)))
cal_count=0
for _ in range(100000):
    raw=rng.randrange(4095);gain=rng.randint(900000,1100000);offset=rng.randint(-100,100)
    scaled=raw*(gain-1000000)+500000
    trim=scaled//1000000
    value=raw+trim+offset
    assert value==(raw*gain+500000)//1000000+offset
    cal_count+=1
for cal in range(1,4096,7):
    for raw in range(max(1,3000*cal//3600),min(4095,3000*cal//2500)+1,7):
        n=3000*cal
        if 2500*raw<=n<=3600*raw:
            assert n//raw*1000+(n%raw)*1000//raw==3000000*cal//raw
            cal_count+=1
result={'exact_muldiv_cases':count,'exact_gain_and_reference_cases':cal_count,'passed':True,
        'proof_bounds':'16-bit multiplier; divisor <= UINT32_MAX/3; final result <=UINT32_MAX. Horner remainder <divisor; each temporary <3*divisor. No numeric resolution removed.'}
(root/'docs/fixed_math_test.json').write_text(json.dumps(result,indent=2));print(result)
