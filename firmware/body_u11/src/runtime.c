#include <string.h>
#include "board.h"
#include "firmware_config.h"
#include "hub.h"
#include "lease.h"
#include "boot_native.h"
#include "fixed_math.h"
#ifdef BODY_LIFECYCLE
#include "aligned_fields.h"
#endif
extern const uint32_t _boot_store_start[];

static body_hub hub;
static unload_lease lease;
static vc_context voltage;
#ifndef BODY_LIFECYCLE
static uint8_t tx[LINK_MAX_WIRE];
#else
#define tx hub.tx
#endif
#ifdef BODY_LIFECYCLE
static uint16_t saved_mv,verified_mv;
static uint8_t stable_samples;
static bool store_failed,save_deferred;
static uint32_t stable_target;
/* Call from a reserved quiet interval, never from inside a transmission. */
static void save_verified(bool final){
    if(!verified_mv||verified_mv==saved_mv||store_failed)return;
    uint32_t scratch;
    boot_store_ops ops=board_boot_ops();
    if(!final)ops.erase_page=0;
    boot_result r=boot_native_append(ops,_boot_store_start,&scratch,&verified_mv,true);
    save_deferred=(r==BOOT_DEFERRED);
    if(save_deferred)return;
    if(r==BOOT_OK)saved_mv=verified_mv;
    else {store_failed=true;board_diag.fault=0x300u+r;}
}
#endif
#ifdef BODY_LIFECYCLE
#define qualifications target_qualifications
#else
static uint32_t qualifications;
#endif
static uint32_t last_adc,key_at;
static bool regulator;
#ifdef BODY_LIFECYCLE
#define regulator_active ((qualifications&QUAL_PWM)&&regulator)
#else
#define regulator_active regulator
#endif
#ifndef BODY_LIFECYCLE
static link_callback delegated_receive;
static void *delegated_user;
#endif
static uint16_t command_sequence;
static bool command_seen;

#ifdef BODY_LIFECYCLE
void board_voltage_status(uint8_t out[16]){
    memcpy(out,"VOLT",4);
    put16(out+4,regulator_active?(uint16_t)voltage.requested_mV:0);
    put16(out+6,saved_mv);put16(out+8,command_sequence);
    out[10]=(command_seen?1u:0u)|(store_failed?2u:0u)|(regulator_active?4u:0u)|(hub.mode_synced?8u:0u)|(save_deferred?16u:0u);
    out[11]=(uint8_t)qualifications;
    put32(out+12,hub.clicks);
}
#endif
static uint32_t get32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static uint16_t corrected(uint16_t raw,uint32_t gain,int16_t offset){
    /* The validated +/-100,000 ppm at 12 bits stays within +/-409,500,000.
       Bias by 410 counts so integer division always rounds downward. */
    int32_t delta=(int32_t)raw*((int32_t)gain-1000000);
    uint32_t biased=(uint32_t)(410500000+delta)/1000000u;
    int32_t value=raw+(int32_t)biased-410+offset;
    return value<0?0:value>4095?4095:(uint16_t)value;
}
static bool configuration_ok(void){
#ifndef BODY_LIFECYCLE
    qualifications=target_qualifications;
#endif
#ifdef BODY_LIFECYCLE
    if((qualifications&~31u)||((qualifications&QUAL_PWM)&&
       (qualifications&7u)!=7u))return false;
#endif
    if(target_config.magic!=0x4d444346u||target_config.version!=1||(qualifications&~63u)||
       target_config.bat_gain_ppm<900000||target_config.bat_gain_ppm>1100000||
       target_config.servo_gain_ppm<900000||target_config.servo_gain_ppm>1100000||
       target_config.bat_offset<-100||target_config.bat_offset>100||target_config.servo_offset<-100||target_config.servo_offset>100)return false;
    vc_config calibrated=target_config.voltage;
    calibrated.calibration_qualified=(qualifications&QUAL_PWM)!=0;
    return vc_init(&voltage,calibrated);
}
#ifdef BODY_LIFECYCLE
void board_control_request(uint8_t kind,uint16_t seq,const uint8_t *p,uint16_t n){
    if(kind==10){
        if(n==9)(void)hub_sync_action(&hub,get_aligned32(p),get_aligned32(p+4),p[8]);
    }else if(kind==9){
        if(n==4&&get_aligned32(p)==hub.sensor.boot&&verified_mv&&verified_mv!=saved_mv&&!store_failed){
            board_uart_quiesce();save_verified(false);board_uart_init();
        }
    }else if(n==8&&p[0]==1&&!p[1]&&get32(p+2)==hub.sensor.boot&&regulator_active&&
             (!command_seen||(int16_t)(seq-command_sequence)>0)&&
             vc_request(&voltage,(uint16_t)p[6]|(uint16_t)p[7]<<8)){
        if(verified_mv!=voltage.requested_mV)verified_mv=0;
        command_seen=true;command_sequence=seq;
    }
}
#else
static void application_receive(void *u,uint8_t src,uint8_t dst,uint8_t kind,uint16_t seq,const uint8_t *p,uint16_t n,uint32_t at){
    (void)u;
    if(kind==8){ /* opt-in voltage request; no direct GPIO/power-cut command */
        if(src!=LINK_HOST||dst!=LINK_BODY||n!=8||p[0]!=1||p[1]||
           get32(p+2)!=hub.sensor.boot||hub.now_us-at>5000u||lease.active||lease.faults||
           !(hub.power.state==PM_RUNNING||hub.power.state==PM_PAUSED)||
           (command_seen&&(!(uint16_t)(seq-command_sequence)||(uint16_t)(seq-command_sequence)>=32768u))||
           !regulator_active||!vc_request(&voltage,(uint16_t)p[6]|(uint16_t)p[7]<<8)){
            ++hub.rejected;return;
        }
        command_seen=true;command_sequence=seq;++hub.accepted;return;
    }
    delegated_receive(delegated_user,src,dst,kind,seq,p,n,at);
}
#endif
__attribute__((noinline)) static void sample_adc(void){
    board_adc a;
    if(!board_adc_read(&a))goto invalid;
    uint16_t cal=*(const uint16_t *)0x1fff756au;
    if(!a.raw[4]||!cal)goto invalid;
    uint32_t mv_numerator=3000u*cal;
    if(cal>4095u||mv_numerator<2500u*a.raw[4]||mv_numerator>3600u*a.raw[4])goto invalid;
#ifdef BODY_LIFECYCLE
    uint32_t vref_uv=fixed_muldiv16(3000000u,cal,a.raw[4],false);
#else
    uint32_t vref_uv=(mv_numerator/a.raw[4])*1000u+((mv_numerator%a.raw[4])*1000u)/a.raw[4];
#endif
    bool valid=true; /* VREF bounds already checked with full precision above */
#ifndef BODY_LIFECYCLE
    valid=(qualifications&QUAL_BAT_ADC)!=0;
#endif
    body_adc(&hub.sensor,corrected(a.raw[0],target_config.bat_gain_ppm,target_config.bat_offset),
             corrected(a.raw[1],target_config.servo_gain_ppm,target_config.servo_offset),vref_uv,valid,a.at_ms);
#ifdef BODY_LIFECYCLE
    hub.sensor.calibrated=hub.sensor.adc_valid&&(qualifications&3u)==3u;
#endif
    if(hub.sensor.adc_valid){
        hub.sensor.current_adc=a.raw[2];
        hub.sensor.ntc_adc=a.raw[3];
        hub.sensor.vdda_mv=(uint16_t)(vref_uv/1000u);
    }
    goto feedback;
invalid:
    hub.sensor.adc_valid=0;
    hub.sensor.calibrated=0;
feedback:
    if(regulator_active){
#ifdef BODY_LIFECYCLE
        /* TIM3 keeps counting while Flash stalls instruction fetch and SysTick. */
        static uint32_t previous_us;
        uint32_t us=board_us();
        bool missed=voltage.state==VC_ACTIVE && us-previous_us>voltage.cfg.max_tick_gap_ms*1000u;
        previous_us=us;
#endif
        vc_tick_feedback(&voltage,board_ms(),hub.sensor.adc_valid,hub.sensor.battery_mv,
            hub.sensor.adc_valid&&(qualifications&QUAL_SERVO_ADC),hub.sensor.adc_at,hub.sensor.servo_mv);
        vc_outputs o=vc_get(&voltage);
        /* Main host rail is held through pause and shutdown-wait. */
#ifdef BODY_LIFECYCLE
        if(o.boost_enable&&(missed||o.sample_hold||
           hub.sensor.servo_mv>VC_SERVO_RUNTIME_TARGET_MAX_MV)){
            board_disable_boost();
            regulator=false;verified_mv=0;board_diag.fault=0x400;
            return;
        }
#endif
        if(o.valid)board_pwm_set(o.high_ticks,o.boost_enable);
#ifdef BODY_LIFECYCLE
        uint32_t target=voltage.requested_mV-VC_FEEDBACK_RESERVE_MV;
        if(stable_target!=target||!o.boost_enable||o.sample_hold||voltage.applied_uV!=target*1000u||
           hub.sensor.servo_mv+25u<target||hub.sensor.servo_mv>target+25u){
            stable_target=target;stable_samples=0;verified_mv=0;
        }else if(stable_samples<100 && ++stable_samples==100){
            verified_mv=(uint16_t)voltage.requested_mV;
        }
#endif
    }
}
/* Also serviced during an IMU register wait. RX/lease processing has no I2C
 * calls. A reply sees the last fully published sensor sample. */
void board_service_uart(void){
    /* Release the completed lease before parsing bytes from the next host frame. */
    hub.now_ms=board_ms();hub.now_us=board_us();
    uint32_t released_us;
    int done=board_tx_complete(&released_us);
    if(done){
        hub.now_us=released_us;
        unload_tx_done(&lease,done>0);
    }
    if(board_uart_fault())unload_uart_fault(&lease);
    uint8_t b;uint32_t at;unsigned budget=BOARD_RX_SLOTS;
    while(budget--&&board_rx(&b,&at)){
        hub.now_us=board_us();hub.now_ms=board_ms();
        unload_feed(&lease,b,at);
    }
    hub.now_us=board_us();
    unload_tick(&lease);
    uint16_t n=unload_take_tx(&lease,tx);
    if(n){board_tx_guard(lease.tx_native?0u:50u);if(!board_tx(tx,n,lease.lease_end))unload_tx_done(&lease,false);}
}

int main(void){
    if(!board_init()){board_diag.fault=1;for(;;){}}
    if(!configuration_ok()){board_diag.fault=2;for(;;){}}
#ifndef BODY_LIFECYCLE
    if(!(qualifications&QUAL_BAT_ADC)){
        board_diag.fault=0x200;
        for(;;){board_adc a;(void)board_adc_read(&a);}
    }
#endif
    boot_store_ops store=board_boot_ops();uint32_t epoch=0;
#ifdef BODY_LIFECYCLE
    boot_result boot=boot_native_append(store,_boot_store_start,&epoch,&saved_mv,false);
#else
    boot_result boot=boot_native_next(store,_boot_store_start,&epoch);
#endif
    if(boot!=BOOT_OK){
        /* No silent provisioning/fresh epoch reset. Raw ADC remains available
         * to SWD while power outputs and shared UART TX remain untouched. */
        board_diag.fault=0x100u+boot;for(;;){board_adc a;(void)board_adc_read(&a);}
    }
    uint32_t ms=board_ms(),us=board_us();
    if(!hub_init(&hub,epoch,ms,us,(qualifications&QUAL_KERNEL)!=0,
#ifdef BODY_LIFECYCLE
         false,(qualifications&QUAL_BAT_ADC)!=0,
#else
         (qualifications&MODE_ACK_TIMER)!=0,true,
#endif
         board_i2c_read,board_i2c_write,0)) {board_diag.fault=3;for(;;){}}
#ifdef BODY_LIFECYCLE
    unload_start_board(&lease,&hub);
#else
    unload_config c={.qualified=(qualifications&QUAL_STOP)!=0,.reply_max_us=target_config.stop_reply_us};
    memcpy(c.ids,target_config.ids,15);
    if(!unload_init(&lease,&hub,c)){board_diag.fault=4;for(;;){}}
    delegated_receive=hub.parser.receive;delegated_user=hub.parser.user;
    hub.parser.receive=application_receive;hub.parser.user=0;
#endif
    if(qualifications&QUAL_PWM){
        if((qualifications&QUAL_SERVO_ADC)&&!vc_enable_feedback(&voltage,true)) {board_diag.fault=5;for(;;){}}
        uint32_t initial=target_config.initial_mv;
#ifdef BODY_LIFECYCLE
        if(saved_mv>=voltage.cfg.request_min_mV&&saved_mv<=voltage.cfg.request_max_mV)initial=saved_mv;
#endif
        if(!vc_request(&voltage,initial)||!vc_arm(&voltage,ms)){board_diag.fault=6;for(;;){}}
        board_pwm_init(target_config.voltage.period_ticks);regulator=true;
    }
    board_power_init();board_uart_init();last_adc=ms-2u;key_at=ms;
    board_watchdog_start();
#ifdef BODY_LIFECYCLE
    /* hub_init() stamps the UV scheduling deadline before body_init() (IMU
     * I2C) and the board/PWM/UART inits above. With the battery ADC qualified,
     * that startup time exceeded PREFAB_UV_MAX_GAP_MS on R22G and the first
     * tick latched ADC_fault -> shutdown request at ~11 ms. Re-arm the deadline
     * at the start of the real scheduling loop. */
    hub.protection.uv.last=board_ms();
#endif
    for(;;){
        board_service_uart();
        ms=board_ms();
        if((uint32_t)(ms-key_at)>=5u){unload_key_sample(&lease,ms,true,board_key_pressed());key_at=ms;}
#ifdef BODY_LIFECYCLE
        if(hub.power.state==PM_EMERGENCY_CUT)goto cut;
#endif
        if((uint32_t)(ms-last_adc)>=2u){sample_adc();last_adc=ms;}
        uint32_t acc,gyr;uint8_t mask=board_imu_irqs(&acc,&gyr);
        if(mask&1)body_drdy(&hub.sensor,1,acc);
        if(mask&2)body_drdy(&hub.sensor,2,gyr);
        /* IRQ stamps may have advanced during the ADC scan. */
        ms=board_ms();us=board_us();
        hub_tick(&hub,ms,us);
        board_service_uart();
        if(pm_get_outputs(&hub.power).main_power_kill){
#ifdef BODY_LIFECYCLE
cut:
            board_uart_quiesce();
            board_disable_boost();
            if(hub.power.state==PM_POWER_CUT)save_verified(true);
            board_kill();
            for(;;)board_watchdog_kick(); /* an independent supply may keep U11 alive */
#else
            board_kill();
#endif
        }
        board_watchdog_kick();
    }
}
