#include "completion_pattern.h"
#include <assert.h>
#include <stdio.h>
static bool waveform(uint32_t t,uint32_t start) {
    uint32_t d=t-start;
    return t>=start && (d<100 || d>=200);
}
int main(void) {
    cp_context p;
    cp_reset(&p);
    for(uint32_t t=0;t<=500;++t)
        assert(!cp_sample(&p,t,true,t>=100)); /* Short to active after arming. */
    for(unsigned fail=0;fail<350;++fail) {
        cp_reset(&p);
        for(uint32_t t=0;t<400;++t) {
            bool yes=cp_sample(&p,t,t!=fail,waveform(t,50));
            if(fail>=20 && fail<=280) assert(!yes); /* Interrupted qualification. */
        }
    }
    cp_reset(&p);
    for(uint32_t t=0;t<280;++t) assert(!cp_sample(&p,t,true,waveform(t,50)));
    assert(cp_sample(&p,280,true,true));
    assert(cp_sample(&p,281,true,true));
    assert(!cp_sample(&p,282,false,true));
    cp_reset(&p);
    for(uint32_t d=0;d<=300;++d) {
        uint32_t t=UINT32_MAX-100u+d;
        bool h=d>=50 && (d<150 || d>=250);
        assert(cp_sample(&p,t,true,h)==(d>=280));
    }
    puts("PASS: final100/100/active signature; stuck-high, invalid acquisition and wrap");
    return 0;
}
