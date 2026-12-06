#include "body.h"
#include "link.h"
#include "shutdown_bus.h"
#include "body_sensor.h"
#include <string.h>
static uint32_t u32(const uint8_t *p){return p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static unsigned u16(const uint8_t *p){return p[0]|(unsigned)p[1]<<8;}
static void put32(uint8_t *p,uint32_t v){for(int i=0;i<4;++i)p[i]=(uint8_t)(v>>(8*i));}
static void put16(uint8_t *p,unsigned v){p[0]=v;p[1]=v>>8;}
struct receipt {uint16_t seq; unsigned count; bool valid; struct state *s;};
static void received(void *arg,uint8_t src,uint8_t dst,uint8_t kind,uint16_t seq,const uint8_t *p,uint16_t n,uint32_t stamp) {
    (void)stamp;struct receipt *r=arg;
    if(src!=LINK_BODY || dst!=LINK_HOST || seq!=r->seq || (kind!=LINK_STATE && kind!=7))return;
    r->count++;
    struct state *s=r->s;const uint8_t *power=p;
    if(kind==LINK_STATE){
        if(n!=104 || memcmp(p,"MB",2) || (p[2]!=1 && p[2]!=2) || p[3]&~7 ||
           u16(p+62)!=body_crc16(p,62) || p[48] || p[49]!=2 || u32(p+4)!=u32(p+72))return;
        power=p+64;s->sample=true;s->adc_seq=u32(p+20);s->adc_fresh=(p[3]&2)&&u32(p+28)<=100;
        s->adc_age_ms=u32(p+28);
        s->imu_seq=u32(p+8);s->imu_at=u32(p+12);s->imu_age_ms=u32(p+16);
        s->imu_fresh=(p[3]&1) && s->imu_age_ms<=50;
        for(unsigned i=0;i<3;i++){
            s->acc[i]=(int16_t)u16(p+36+2*i);s->gyr[i]=(int16_t)u16(p+42+2*i);
        }
        if(p[2]==2){
            s->current_adc=u16(p+52);s->ntc_adc=u16(p+54);s->vdda_mv=u16(p+56);
        }
        s->calibrated=p[3]&4;s->battery_mv=u16(p+32);s->servo_mv=u16(p+34);
    }else{
        if(n!=76 || memcmp(p+40,"DKUL\2",5) || p[45]<1 || p[45]>5 || !p[46] || p[46]>15 ||
           (p[47]!=1 && p[47]!=2) || u32(p+72)!=sd_crc32c(p,72) || u32(p+48)!=u32(p+8) || !u32(p+52))return;
        s->event=u32(p+52);s->roster=p[46];s->stop_status=p[45];s->reason=p[47];
        s->attempted=u16(p+56);s->acked=u16(p+58);
        unsigned all=(1u<<s->roster)-1;
        if((s->attempted&~all)||(s->acked&~s->attempted)||(s->stop_status==1&&s->acked!=all))return;
    }
    if(memcmp(power,"DKRQ\2",5) || power[5]&~63 || power[6]!=40 || power[7]>7 ||
       !u32(power+8) || u32(power+36)!=sd_crc32c(power,36))return;
    s->boot=u32(power+8);s->session=u32(power+12);s->mode=power[7];s->flags=power[5];
    memcpy(s->token,power+16,16);
    if(((s->mode==3||s->mode==4)!=(bool)(s->flags&1)) || ((s->flags&1)&&!s->session) ||
       (s->reason==2 && !(s->flags&1)))return;
    if((s->mode==1 || s->mode==2) && !memcmp(power+16,"VOLT",4)){
        s->voltage_status=true;s->requested_mv=u16(power+20);s->saved_mv=u16(power+22);
        s->voltage_seq=u16(power+24);s->voltage_flags=power[26];s->qualifiers=power[27];s->clicks=u32(power+28);
    }
    r->valid=true;
}
bool get_state(struct bus *b,uint16_t seq,uint32_t boot,uint32_t seen,struct state *s) {
    uint8_t p[12]={2,0},wire[LINK_MAX_WIRE],rx[1024];
    put16(p+2,11000);put32(p+4,boot);put32(p+8,seen);
    uint16_t n=link_encode(wire,sizeof wire,LINK_HOST,LINK_BODY,6,seq,p,sizeof p);
    int got=bus_transfer(b,wire,n,rx,sizeof rx,11000);
    *s=(struct state){0};struct receipt r={.seq=seq,.s=s};link_parser parser;link_init(&parser,received,&r);
    for(int i=0;i<got;i++)link_feed(&parser,rx[i],(uint32_t)i*10);
    return r.valid && r.count==1 && parser.errors==0;
}
static bool send(struct bus *b,unsigned kind,uint16_t seq,const uint8_t *p,unsigned n) {
    uint8_t w[LINK_MAX_WIRE],echo[256];
    uint16_t size=link_encode(w,sizeof w,LINK_HOST,LINK_BODY,kind,seq,p,n);
    return size && bus_transfer(b,w,size,echo,sizeof echo,1500)>=0;
}
bool send_ready(struct bus *b,uint16_t seq,const struct ticket *t) {
    uint8_t p[36]={'D','K','R','D',1,1,36,0};
    put32(p+8,t->boot);put32(p+12,t->session);memcpy(p+16,t->token,16);put32(p+32,sd_crc32c(p,32));
    return send(b,LINK_READY,seq,p,sizeof p);
}
bool send_shutdown(struct bus *b,uint16_t seq,const struct ticket *t,bool final) {
    uint8_t p[SD_PAYLOAD_SIZE];
    return sd_encode(p,final?SD_KIND_KERNEL_FINAL:SD_KIND_ACK,t->session,t->token) &&
        send(b,final?LINK_FINAL:LINK_ACK,seq,p,sizeof p);
}
bool send_voltage(struct bus *b,uint16_t seq,uint32_t boot,unsigned mv) {
    if(!boot || mv<7000 || mv>9300)return false;
    uint8_t p[8]={1,0};put32(p+2,boot);put16(p+6,mv);
    return send(b,8,seq,p,sizeof p);
}
bool sync_action(struct bus *b,uint16_t seq,uint32_t boot,uint32_t clicks,bool paused){
    uint8_t p[9];put32(p,boot);put32(p+4,clicks);p[8]=paused;
    return send(b,10,seq,p,sizeof p);
}
bool maintenance(struct bus *b,uint16_t seq,uint32_t boot) {
    uint8_t p[4];put32(p,boot);
    bool ok=send(b,9,seq,p,sizeof p);
    /* Even if the response/turnaround was uncertain, the MCU might be writing. */
    delay_us(120000);return ok;
}
static int native_query(struct bus *b,uint8_t w[11],uint8_t reply[128]){
    uint8_t rx[128];
    for(unsigned i=3;i<9;i++)w[9]+=w[i];
    int n=bus_transfer(b,w,11,rx,sizeof rx,5000);
    int prefix=n>=11&&!memcmp(rx,w,11)?11:n>=10&&!memcmp(rx,w+1,10)?10:-1;
    if(prefix<0)return -1;
    n-=prefix;memcpy(reply,rx+prefix,n);return n;
}
static bool valid_reply(const uint8_t *a,int n,const uint8_t *w){
    if(n!=10 || a[0]!=w[1] || a[1]!=w[2] || a[2]!=w[3] || a[9]!=0xed)return false;
    uint8_t sum=0;
    for(unsigned i=2;i<8;i++)sum+=a[i];
    return sum==a[8];
}
bool identify(struct bus *b,unsigned id){
    static const uint8_t fw[][4]={{0xd3,0x18,0x11,0x01},{0x33,0x18,0x04,0x24}};
    if(id!=14 && id!=15)return false;
    uint8_t w[11]={0,0xfc,0xcf,id,1,0,0,0,0,0,0xed},a[128];
    int n=native_query(b,w,a);
    return valid_reply(a,n,w) && a[3]==0xaa && !memcmp(a+4,fw[id-14],4);
}
int native(struct bus *b,unsigned id,unsigned position,unsigned ticks,bool read) {
    if((id!=14 && id!=15) || (!read && !(position==255 && ticks==0) && (position>240 || ticks<5 || ticks>250)))return -1;
    uint8_t w[11]={0,0xfa,0xaf,id,read?3:1,read?0:position,read?0:ticks,0,0,0,0xed},a[128];
    int n=native_query(b,w,a);
    if(!read)return n==1 && a[0]==0xaa+id?0:-1;
    if(!valid_reply(a,n,w) || (a[3]!=0xaa&&a[3]!=0) || a[6] || a[7]>240)return -1;
    return a[7];
}
