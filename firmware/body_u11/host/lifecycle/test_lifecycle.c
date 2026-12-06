/* Run the shipping Linux owner and late FINAL exchange against the shipping
 * U11 protocol/power core. Only the physical UART/clock and OS job are faked. */
#define _GNU_SOURCE
#define perror fixture_perror
#define fork fake_fork
#define waitpid fake_waitpid
#define load_ticket fake_load
#define save_ticket fake_save
#include "daemon.c"
#undef perror
#undef fork
#undef waitpid
#undef load_ticket
#undef save_ticket
#include "lease.h"
#include <assert.h>

static body_hub mcu;
static unload_lease grant;
static struct ticket record;
static bool have_record,link_up=true,stored,servo_ack=true;
static unsigned jobs,native_stops,model_moves;
static uint64_t us;
static uint8_t qualifications=8;
void fixture_perror(const char *label){
    if(!strcmp(label,"r22 handoff") && !stored && errno==ENOSPC){
        static bool printed;
        if(!printed)puts("EXPECTED simulated handoff ENOSPC; host may shut down, U11 retains power");
        printed=true;
        return;
    }
    fprintf(stderr,"unexpected fixture errno: %s: %s\n",label,strerror(errno));abort();
}
void board_voltage_status(uint8_t out[16]){
    memset(out,0,16);memcpy(out,"VOLT",4);out[11]=qualifications;out[10]=mcu.mode_synced?8:0;memcpy(out+12,&mcu.clicks,4);
}
pid_t fake_fork(void){jobs++;return 4321;}
pid_t fake_waitpid(pid_t p,int *status,int options){assert(p==4321 && options==WNOHANG);*status=0;return p;}
bool fake_load(struct ticket *t){*t=record;return have_record;}
bool fake_save(const struct ticket *t){record=*t;if(!stored)errno=ENOSPC;return have_record=stored;}
int64_t clock_us(void){return us;}
static void advance(unsigned dt){
    us+=dt;
    hub_tick(&mcu,us/1000,us);
    unload_tick(&grant);
}
void delay_us(unsigned dt){while(dt>50){advance(50);dt-=50;}advance(dt);}
static int no_i2c(void *u,uint8_t a,uint8_t r,uint8_t *data,uint16_t n){
    (void)u;(void)a;(void)r;(void)data;(void)n;return -1;
}
static int no_write(void *u,uint8_t a,uint8_t r,uint8_t d){
    (void)u;(void)a;(void)r;(void)d;return -1;
}
int bus_transfer(struct bus *b,const uint8_t *w,size_t n,uint8_t *rx,size_t capacity,unsigned window){
    (void)b;
    if(!link_up){delay_us(window);return -1;}
    assert(n<=capacity);
    memcpy(rx,w,n);size_t used=n;
    if(n==11 && w[0]==0 && w[1]==0xfa && (w[3]==14 || w[3]==15) && w[4]==1){
        assert(w[10]==0xed);
        rx[used++]=0xaa+w[3];model_moves++;
        delay_us(window);return used;
    }
    for(size_t i=0;i<n;i++){advance(10);unload_feed(&grant,w[i],us);}
    uint64_t end=us+window;
    while(us<end){
        advance(10);
        uint8_t out[LINK_MAX_WIRE];
        unsigned count=unload_take_tx(&grant,out);
        if(!count)continue;
        assert(used+count+1<=capacity);
        memcpy(rx+used,out,count);used+=count;
        bool native=grant.tx_native;
        if(native){
            assert(count==11 && out[4]==1 && out[5]==255 && out[6]==0);
            native_stops++;
        }
        for(unsigned j=0;j<count;++j){
            advance(10);
            if(native)unload_feed(&grant,out[j],us);
        }
        unload_tx_done(&grant,true);
        if(native && servo_ack){
            advance(40);rx[used++]=0xaa+out[3];unload_feed(&grant,0xaa+out[3],us);
        }
    }
    return used;
}
static link_callback rest;
static void *rest_arg;
static void dispatch(void *user,uint8_t src,uint8_t dst,uint8_t kind,uint16_t seq,
                     const uint8_t *p,uint16_t n,uint32_t stamp){
    (void)user;
    if(kind!=10){rest(rest_arg,src,dst,kind,seq,p,n,stamp);return;}
    if(src!=LINK_HOST||dst!=LINK_BODY||n!=9||grant.active||grant.faults||
       mcu.now_us-stamp>1000||p[8]>1)return;
    uint32_t boot,clicks;memcpy(&boot,p,4);memcpy(&clicks,p+4,4);
    hub_sync_action(&mcu,boot,clicks,p[8]);
}
static void press_short(void){
    uint32_t old=mcu.clicks;
    for(unsigned i=0;i<16;++i){
        delay_us(10000);
        hub_key_sample(&mcu,us/1000,true,i>=6 && i<11);
    }
    assert(mcu.clicks==old+1);
}
static void poll_times(struct owner *o,int count){while(count--)update(o);}
static void expect_command(struct owner *o,const char *command,const char *expected){
    int pair[2];assert(!socketpair(AF_UNIX,SOCK_SEQPACKET,0,pair));
    assert(send(pair[0],command,strlen(command),0)==(ssize_t)strlen(command));
    client(o,pair[1]);
    char reply[512]={0};assert(recv(pair[0],reply,sizeof(reply)-1,0)>0);
    assert(!strcmp(reply,expected));
    close(pair[0]);close(pair[1]);
}
static int begin_action(struct owner *o){
    int pair[2];assert(!socketpair(AF_UNIX,SOCK_SEQPACKET,0,pair));
    assert(send(pair[0],"BEGIN 57",8,0)==8);client(o,pair[1]);close(pair[1]);
    char reply[32]={0};assert(recv(pair[0],reply,sizeof(reply)-1,0)>0 && !strcmp(reply,"OK"));
    return pair[0];
}
static void reset(bool final_qual){
    us=10000;have_record=false;stored=true;link_up=true;servo_ack=true;native_stops=0;jobs=0;model_moves=0;
    assert(hub_init(&mcu,57,us/1000,us,final_qual,false,false,no_i2c,no_write,NULL));
    assert(unload_init(&grant,&mcu,(unload_config){true,{14,15},300}));
    rest=mcu.parser.receive;rest_arg=mcu.parser.user;link_init(&mcu.parser,dispatch,NULL);
}
static void test_final(bool qualify,bool acknowledge_servos){
    reset(qualify);
    struct owner o={.epoch=73};
    poll_times(&o,3);
    assert(o.fresh && !o.running && o.boot==57 && !jobs && native_stops==2);
    press_short();poll_times(&o,3);
    assert(!o.actor_pid && !o.running && o.clicks==1 && native_stops==2);
    assert(!hub_sync_action(&mcu,57,0,0));
    assert(!hub_sync_action(&mcu,58,1,0));
    int membership=begin_action(&o);poll_times(&o,3);assert(o.running);
    char move[80];snprintf(move,sizeof move,"MOVE %"PRIu64" 14 150 5",o.epoch);
    expect_command(&o,move,"OK");assert(model_moves==1);
    press_short();poll_times(&o,3);assert(o.paused && !o.running && o.stops_ok && native_stops==4);
    expect_command(&o,move,"ERR gated");assert(model_moves==1);
    uint64_t same_epoch=o.epoch;
    poll_times(&o,3);assert(o.epoch==same_epoch && !o.running && native_stops==4);
    press_short();poll_times(&o,3);assert(!o.paused && o.running);
    press_short();press_short();poll_times(&o,5);
    assert(!o.paused && o.running && o.clicks==5 && native_stops==6);
    expect_command(&o,move,"ERR gated");assert(model_moves==1);
    close(membership);poll_times(&o,3);assert(!o.actor_pid && !o.running && native_stops==8);
    servo_ack=acknowledge_servos;
    assert(hub_shutdown_request(&mcu));
    for(int i=0;i<8;++i)update(&o);
    assert(o.pending && !o.running && o.have_ticket && o.accepted && jobs==1);
    assert(!pm_get_outputs(&mcu.power).main_power_kill && mcu.power.ack_received);
    assert(o.stops_ok==acknowledge_servos && native_stops==10);
    struct ticket wrong=record;wrong.boot++;
    assert(final_exchange(&o.bus,&wrong)!=0 && !mcu.shutdown.final_seen);
    wrong=record;wrong.token[3]^=1;
    assert(final_exchange(&o.bus,&wrong)!=0 && !mcu.shutdown.final_seen);
    assert(final_exchange(&o.bus,&record)==0);
    assert(pm_get_outputs(&mcu.power).main_power_kill==qualify);
}
static void test_failures(void){
    reset(true);struct owner o={0};
    assert(hub_shutdown_request(&mcu));update(&o);assert(o.pending);
    link_up=false;delay_us(1100000);update(&o);update(&o);
    assert(jobs==1 && o.accepted && !mcu.shutdown.final_seen);
    assert(final_exchange(&o.bus,&record)!=0 && !pm_get_outputs(&mcu.power).main_power_kill);
    reset(true);o=(struct owner){0};stored=false;assert(hub_shutdown_request(&mcu));
    update(&o);delay_us(1100000);update(&o);update(&o);
    assert(jobs==1 && !o.have_ticket && !mcu.shutdown.armed);
    assert(!send_voltage(&o.bus,1,57,9400));
}
static void write_text(const char *path,const char *str){
    FILE *f=fopen(path,"we");assert(f);assert(fputs(str,f)>=0);assert(!fclose(f));
}
static void test_sensors(void){
    reset(true);struct owner o={0};
    poll_times(&o,4);
    body_node *s=&mcu.sensor;
    s->imu_valid=1;s->phase=3;s->imu_seq=35;s->imu_at=us/1000;s->deadline=s->imu_at+51;
    s->acc[0]=-25;s->gyr[1]=72;
    s->adc_valid=1;s->adc_seq=64;s->adc_at=us/1000;s->vdda_mv=3297;s->ntc_adc=2003;
    update(&o);
    assert(o.have_imu && o.imu_seq==35 && o.acc[0]==-25 && o.gyr[1]==72);
    assert(o.have_adc && o.adc_seq==64 && o.vdda_mv==3297 && o.ntc_adc==2003);
    delay_us(105000);update(&o);assert(!o.have_imu && !o.have_adc);
}
static void test_storage(void){
    char mounts[]="/tmp/r22-mount-XXXXXX",swap[]="/tmp/r22-swap-XXXXXX";
    int i=mkstemp(mounts),j=mkstemp(swap);assert(i>=0&&j>=0);close(i);close(j);
    const char *header="Filename Type Size Used Priority\n";
    const char *root_ro="1 0 179:1 / / ro,relatime - ext4 /dev/root ro,errors=continue\n";
    write_text(swap,header);write_text(mounts,root_ro);assert(storage_safe(mounts,swap));
    FILE *f=fopen(mounts,"ae");assert(f);fputs("2 1 0:1 / /run rw - tmpfs tmpfs rw\n",f);fclose(f);assert(storage_safe(mounts,swap));
    f=fopen(mounts,"ae");assert(f);fputs("3 1 8:1 / /data ro - ext4 /dev/sda1 rw\n",f);fclose(f);assert(!storage_safe(mounts,swap));
    write_text(mounts,"1 0 179:1 / / rw - ext4 /dev/root rw\n");assert(!storage_safe(mounts,swap));
    write_text(mounts,root_ro);write_text(swap,"Filename\n/dev/sda partition 1 1 -2\n");assert(!storage_safe(mounts,swap));
    write_text(swap,header);write_text(mounts,"malformed\n");assert(!storage_safe(mounts,swap));
    assert(!send_voltage(NULL,1,1,9400));
    unlink(mounts);unlink(swap);
}
int main(void){
    test_final(true,true);test_final(true,false);test_final(false,true);
    test_failures();test_storage();test_sensors();
    puts("PASS Linux owner + MCU core: idle click, registered task, dedup, double click, resume, process loss, pending, missing servo, ACK, scoped late FINAL, stale ticket, link loss, blocked CUT, storage gates, voltage ceiling");
    return 0;
}
