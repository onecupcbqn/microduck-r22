"""Compare the original 64-bit control against the linked-source 32-bit control."""
import json,subprocess
from pathlib import Path
root=Path(__file__).resolve().parents[1]
old=root.parent/'inputs/firmware/R22_voltage_control'
build=root/'build'
driver=build/'voltage_compare.c'
driver.write_text(r'''#include "voltage_control.h"
#include <stdio.h>
static uint32_t rnd(uint32_t *s){return *s=*s*1664525u+1013904223u;}
int main(void){
    uint32_t seed=42;
    for(unsigned run=0;run<150;run++){
        vc_config c={4000+rnd(&seed)%1000,10000+rnd(&seed)%6000,7000,9300,
            1+rnd(&seed)%100000,1+rnd(&seed)%100,1+rnd(&seed)%50,100,10000,true};
        vc_context v;uint32_t t=UINT32_MAX-2500;
        if(!vc_init(&v,c)||(run%2 && !vc_enable_feedback(&v,true))||!vc_arm(&v,t))return 2;
        for(unsigned i=0;i<5000;i++){
            uint32_t x=rnd(&seed);t+=1+(x%97==0?50:x%4);
            if(i%1200==0)vc_request(&v,7000+x%2301);
            vc_tick_feedback(&v,t,(x%997)!=0,6500,(x%983)!=0,t-(x%977==0?100:0),7500+x%1300);
            vc_outputs o=vc_get(&v);
            printf("%u %u %u %u %u %u %d %u\n",o.high_ticks,o.applied_mV,o.requested_mV,
                o.boost_enable,o.sample_hold,o.state,o.feedback_trim_uV,o.feedback_saturated);
        }
    }
}
''')
import hashlib
hashes=[]
for tag,base,extra in [('old',old,[]),('new',root/'core',[root/'core/fixed_math.c'])]:
    exe=build/('voltage_compare_'+tag)
    subprocess.run(['gcc','-O2','-fsanitize=undefined','-fno-sanitize-recover=undefined','-I'+str(base),str(driver),base/'voltage_control.c',*extra,'-o',exe],check=True)
    h=hashlib.sha256()
    with subprocess.Popen([exe],stdout=subprocess.PIPE) as proc:
        while chunk:=proc.stdout.read(65536):h.update(chunk)
        assert proc.wait()==0
    hashes.append(h.hexdigest())
assert hashes[0]==hashes[1]
(root/'docs/voltage_equivalence.json').write_text(json.dumps(dict(compared_ticks=750000,output_sha256=hashes[0]),indent=2))
print('750000 voltage output tuples agree')
