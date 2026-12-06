#include "lease.h"
#include <assert.h>
#include <stdio.h>
extern int fx_init(uint32_t,uint32_t,uint32_t,int,int),fx_lease_init(int,int),fx_take(uint8_t *),fx_kill(void),fx_ack(void);
extern void fx_tick(uint32_t,uint32_t),fx_feed(uint8_t,uint32_t),fx_done(int);
extern uint32_t fx_request(void);
extern void pin_reset(int);
extern int pin_apply(int);
static uint32_t rnd=0x8c4721u;
static uint32_t random_u32(void){rnd=rnd*1664525u+1013904223u;return rnd;}
int main(void){
    unsigned native=0,total=0;
    for(unsigned run=0;run<2000;run++){
        pin_reset((int)(run%8u));assert(pin_apply(1)==(run%8u==0u));
        uint32_t origin=run%2u?0xfffff800u:100u,t=0;
        assert(fx_init(run+1,1000,origin,0,1)&&fx_lease_init(1,400));(void)fx_request();
        uint8_t payload[12]={2,0,(uint8_t)LEASE_MAX_US,(uint8_t)(LEASE_MAX_US>>8)},wire[LINK_MAX_WIRE],out[LINK_MAX_WIRE];
        uint16_t n=link_encode(wire,sizeof(wire),LINK_HOST,LINK_BODY,LEASE_KIND,(uint16_t)run,payload,12);
        for(unsigned i=0;i<32;i++){fx_tick(1000+t/1000,origin+t);fx_feed((uint8_t)random_u32(),origin+t);t+=10;total++;}
        for(unsigned i=0;i<n;i++){fx_tick(1000+t/1000,origin+t);fx_feed(wire[i],origin+t);t+=10;total++;}
        uint32_t grant_end=t-10,tx_done=0,ack_at=0;uint8_t ack=0;int inflight=0;
        for(;t<grant_end+14000u;t+=10){
            fx_tick(1000+t/1000,origin+t);
            if(inflight&&t>=tx_done){fx_done(1);inflight=0;}
            if(ack_at&&t>=ack_at){fx_feed(ack,origin+t);ack_at=0;total++;}
            if((random_u32()&255u)==0u){fx_feed((uint8_t)random_u32(),origin+t);total++;}
            int count=fx_take(out);
            if(count){
                assert(!inflight&&t>=grant_end+50u&&t+(uint32_t)count*10u+50u<grant_end+LEASE_MAX_US);
                inflight=1;tx_done=t+(uint32_t)count*10u+50u;
                if(count==11){
                    assert(out[0]==0&&out[1]==0xfa&&out[2]==0xaf&&out[3]>=1&&out[3]<=15&&out[4]==1&&out[5]==255&&out[10]==0xed);
                    native++;ack=(uint8_t)(0xaa+out[3]);
                    if(random_u32()%7u)ack_at=t+110u+100u+10u;
                }else assert(count>=15&&count<=235);
            }
            assert(!fx_kill()&&!fx_ack());
        }
    }
    assert(native>20000u);
    printf("PASS: 2000 reset/wrap runs, %u mixed RX bytes, %u bounded native stops; no unauthorized ACK/CUT\n",total,native);
    return 0;
}
