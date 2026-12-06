#include "body_sensor.h"
#include <string.h>
#include "fixed_math.h"
static const uint8_t settings[][3]={{0x19,0x7c,0},{0x19,0x7d,4},
    /* 400 Hz, OSR4: 40 Hz accel cutoff, same as 100 Hz normal (Bosch Table 8).
     * Publish at the gyro cadence; multiple accel edges can serve one gyro edge. */
    {0x19,0x40,0x8a},{0x19,0x41,0},{0x68,0x0f,2},{0x68,0x10,5},
    /* Body U12 INT1/INT3, active-high push-pull (datasheet 5.3.16/18, 5.5.9-11).
     * The R22G board layer timestamps the two EXTI lines independently. */
    {0x19,0x53,0x0a},{0x19,0x58,0x04},
    {0x68,0x16,0x0d},{0x68,0x18,0x01},{0x68,0x15,0x80}};
static int due(uint32_t now,uint32_t deadline){return (uint32_t)(now-deadline)<0x80000000u;}
static void fail(body_node *n,uint8_t fault){
    n->fault=fault;n->imu_valid=0;n->phase=0;n->acc_irq=n->gyr_irq=0;
    n->deadline=n->now+n->retry_ms;
    n->retry_ms=n->retry_ms<15000u?n->retry_ms*2u:30000u;
}
void body_init(body_node *n,uint32_t boot,uint32_t now,body_read_fn r,body_write_fn w,void *io){
    memset(n,0,sizeof(*n));n->boot=boot;n->read=r;n->write=w;n->io=io;
    n->now=now;n->deadline=now+30u;n->retry_ms=500u;n->fault=1;
}
void body_drdy(body_node *n,uint8_t mask,uint32_t now){
    if(n->phase!=3)return;
    if(mask&1u){n->acc_irq=1;n->acc_irq_at=now;}
    if(mask&2u){n->gyr_irq=1;n->gyr_irq_at=now;}
}
void body_tick(body_node *n,uint32_t now){
    uint8_t a[6],g[6],id,actual;
    n->now=now;
    if(n->phase!=3 && !due(now,n->deadline))return;
    if(n->phase==0){
        if(n->read(n->io,0x19,0,&id,1)){fail(n,5);return;}
        if(id!=0x1e){fail(n,2);return;}
        if(n->read(n->io,0x68,0,&id,1)){fail(n,5);return;}
        if(id!=0x0f){fail(n,2);return;}
        n->setting=0;n->phase=1;
    }
    if(n->phase==1){
        const uint8_t *s=settings[n->setting];
        if(n->write(n->io,s[0],s[1],s[2])){fail(n,3);return;}
        n->deadline=now+1u;n->phase=2;return;
    }
    if(n->phase==2){
        const uint8_t *s=settings[n->setting];
        /* GYRO_BANDWIDTH bit 7 always reads as one (Bosch section 5.5.6). */
        uint8_t mask=(s[0]==0x68 && s[1]==0x10) ? 0x7f : 0xff;
        if(n->read(n->io,s[0],s[1],&actual,1) || ((actual^s[2])&mask)){fail(n,4);return;}
        if(++n->setting<sizeof(settings)/sizeof(settings[0])){n->phase=1;n->deadline=now+1u;return;}
        n->phase=3;n->fault=1;n->retry_ms=500u;n->acc_irq=n->gyr_irq=0;
        n->deadline=now+51u;
    }
    if(n->phase!=3)return;
    if(due(now,n->deadline)){
        n->imu_valid=0;
        if(n->fault!=6)n->fault=7;
    }
    if(n->acc_irq&&n->gyr_irq){
        uint32_t aa=now-n->acc_irq_at,ga=now-n->gyr_irq_at;
        uint32_t skew=aa>ga?aa-ga:ga-aa;
        if(aa>20u||ga>20u||skew>2u){
            if(aa>=ga)n->acc_irq=0;
            if(ga>=aa)n->gyr_irq=0;
            /* Retry with the newer edge. Only published pairs refresh the age. */
            if(n->fault==7)n->fault=6;
            return;
        }
        int result=n->read(n->io,0x19,0x12,a,6);
        if(result==BODY_SAMPLE_REPLACED){n->acc_irq=0;return;}
        if(!result){
            result=n->read(n->io,0x68,2,g,6);
            if(result==BODY_SAMPLE_REPLACED){n->gyr_irq=0;return;}
        }
        if(result){fail(n,5);return;}
        n->acc_irq=n->gyr_irq=0;
        for(unsigned i=0;i<3;++i){
            n->acc[i]=(int16_t)((uint16_t)a[2*i]|((uint16_t)a[2*i+1]<<8));
            n->gyr[i]=(int16_t)((uint16_t)g[2*i]|((uint16_t)g[2*i+1]<<8));
        }
        ++n->imu_seq;n->imu_at=now-(aa>ga?aa:ga);n->imu_valid=1;n->fault=0;
        n->deadline=n->imu_at+51u;
    }
}
/* vref_uv must come from a qualified ADC reference calibration. Nominal board
 * divider gains only; calibrated=1 is an upstream qualification assertion,
 * NOT a calibration produced by this function. SYS_RAW is separate from servo. */
void body_adc(body_node *n,uint16_t bat,uint16_t servo,uint32_t vref_uv,uint8_t calibrated,uint32_t now){
    n->adc_valid=0;n->calibrated=0;
    if(!calibrated||bat>=4095u||servo>=4095u||vref_uv<2500000u||vref_uv>3600000u)return;
    uint32_t bm=fixed_muldiv16(vref_uv*122u,bat,4095u*22u*1000u,false);
    uint32_t sm=fixed_muldiv16(vref_uv*177u,servo,4095u*27u*1000u,false);
    if(bm>12000u||sm>16000u)return;
    n->battery_mv=(uint16_t)bm;n->servo_mv=(uint16_t)sm;
    n->adc_at=now;++n->adc_seq;n->calibrated=n->adc_valid=1;
}
#ifdef BODY_LIFECYCLE
#include "aligned_fields.h"
#else
static void put16(uint8_t *p,uint16_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void put32(uint8_t *p,uint32_t v){for(unsigned i=0;i<4;++i)p[i]=(uint8_t)(v>>(8*i));}
#endif
uint16_t body_crc16(const uint8_t *p,uint16_t len){
    uint16_t crc=0xffffu;
    while(len--){crc^=(uint16_t)*p++<<8;for(unsigned k=0;k<8;++k)crc=(uint16_t)((crc&0x8000u)?((uint32_t)crc<<1)^0x1021u:(uint32_t)crc<<1);}
    return crc;
}
/* A complete snapshot is emitted into an aligned zero-filled frame. */
void body_snapshot(body_node *n,uint8_t p[BODY_LENGTH]){
    uint32_t ia=n->now-n->imu_at,ba=n->now-n->adc_at;
    p[0]='M';p[1]='B';p[2]=1;
    p[3]=(n->imu_valid&&ia<=50u?1u:0u)|(n->adc_valid&&ba<=100u?2u:0u)|(n->calibrated?4u:0u);
    put32(p+4,n->boot);put32(p+8,n->imu_seq);put32(p+12,n->imu_at);put32(p+16,ia);
    put32(p+20,n->adc_seq);put32(p+24,n->adc_at);put32(p+28,ba);
    put16(p+32,n->battery_mv);put16(p+34,n->servo_mv);
    for(unsigned i=0;i<3;++i){put16(p+36+2*i,(uint16_t)n->acc[i]);put16(p+42+2*i,(uint16_t)n->gyr[i]);}
    if(n->vdda_mv){
        p[2]=2;
        put16(p+52,n->current_adc);
        put16(p+54,n->ntc_adc);
        put16(p+56,n->vdda_mv);
    }
    p[48]=0;p[49]=2;p[50]=n->fault;put16(p+62,body_crc16(p,62));
}
uint8_t body_table(void *user,uint16_t address,uint16_t length,uint8_t *out){
    body_node *n=user;_Alignas(4) uint8_t p[BODY_LENGTH]={0};
    if(!out||!length||address<BODY_ADDRESS||length>BODY_LENGTH||address-BODY_ADDRESS>BODY_LENGTH-length)return BODY_ERR_RANGE;
    body_snapshot(n,p);
    memcpy(out,p+address-BODY_ADDRESS,length);return BODY_OK;
}
