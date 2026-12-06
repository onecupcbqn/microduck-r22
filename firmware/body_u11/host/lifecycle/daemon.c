#define _GNU_SOURCE
#include "lifecycle.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
static volatile sig_atomic_t stop;
static void ending(int sig){(void)sig;stop=1;}
struct owner {
    struct bus bus;
    uint16_t seq;
    uint32_t boot,seen, adc_seq;
    uint64_t epoch;
    bool fresh,running,stops_ok,have_adc,have_ticket,accepted,pending;
    uint16_t bat_mv,servo_mv;
    bool calibrated,voltage_status,have_imu;
    uint32_t imu_seq,imu_at;
    int64_t imu_time;
    int16_t acc[3],gyr[3];
    uint16_t current_adc,ntc_adc,vdda_mv;
    unsigned requested_mv,saved_mv,voltage_seq,voltage_flags,qualifiers;
    struct ticket session;
    int64_t next_os,request_time,adc_time,state_time,next_maintenance;
    pid_t poweroff_child, actor_pid;
    int actor_fd;
    bool click_baseline,paused,need_stop;
    uint32_t clicks,release_after;
    uint8_t last_mode;
};
static void gate(struct owner *o,bool allow){
    if(o->running!=allow)++o->epoch;
    o->running=allow;
}
static void forget_action(struct owner *o){
    if(o->actor_pid){
        close(o->actor_fd);
        if(o->last_mode==1 && !o->need_stop){
            o->need_stop=true;o->release_after=o->seen;
        }
    }
    o->actor_pid=0;o->paused=false;
    gate(o,false);
}
static void check_actor(struct owner *o){
    if(!o->actor_pid)return;
    struct pollfd p={.fd=o->actor_fd,.events=POLLIN|POLLRDHUP};
    if(poll(&p,1,0)>0)forget_action(o);
}
/* Click numbers belong to the MCU boot. Only this process decides what an
 * action means. An idle click is acknowledged without starting a producer. */
static void reconcile(struct owner *o,const struct state *s){
    if(!s->voltage_status || o->pending || s->flags&32){gate(o,false);return;}
    if(!o->click_baseline){
        o->clicks=s->clicks;o->click_baseline=true;
    }else if(o->clicks!=s->clicks){
        uint32_t delta=s->clicks-o->clicks;
        if(delta>=0x80000000u){gate(o,false);return;}
        o->clicks=s->clicks;++o->epoch;
        if(o->actor_pid){
            if(!o->paused && s->mode==1 && !o->need_stop){
                o->need_stop=true;o->release_after=o->seen;
            }
            if(delta&1)o->paused=!o->paused;
        }
        fprintf(stderr,"r22 button boot=%u click=%u delta=%u task=%s\n",o->boot,o->clicks,delta,
                !o->actor_pid?"idle":o->paused?"paused":"active");
    }
    if(s->mode==2 && o->need_stop && o->seen>o->release_after && o->stops_ok)
        o->need_stop=false;
    bool want_pause=!o->actor_pid || o->paused || o->need_stop || !o->stops_ok;
    if(want_pause && s->mode==1 && !o->need_stop){
        o->need_stop=true;o->release_after=o->seen;
    }
    bool confirmed=(s->voltage_flags&8) && s->mode==(want_pause?2:1);
    if(!confirmed){
        gate(o,false);
        sync_action(&o->bus,++o->seq,o->boot,o->clicks,want_pause);
        return;
    }
    gate(o,o->actor_pid && !want_pause && (s->qualifiers&8) && o->stops_ok);
}
static void maybe_poweroff(struct owner *o,bool armed){
    if(!o->pending || o->accepted)return;
    int64_t now=clock_us();
    if(o->poweroff_child){
        int status;
        pid_t r=waitpid(o->poweroff_child,&status,WNOHANG);
        if(r>0 || (r<0 && errno!=EINTR)){
            o->poweroff_child=0;
            o->accepted=r>0 && WIFEXITED(status) && !WEXITSTATUS(status);
        }else if(now>o->next_os && r==0){
            kill(o->poweroff_child,SIGKILL);
        }
        return;
    }
    if(now<o->next_os || (!armed && now-o->request_time<1000000))return;
    pid_t child=fork();
    if(!child){
        execl("/bin/systemctl","systemctl","--no-block","poweroff",(char*)0);
        _exit(127);
    }
    if(child>0)o->poweroff_child=child;
    o->next_os=now+2000000;
}
static void update(struct owner *o){
    struct state s;
    check_actor(o);
    if(!get_state(&o->bus,++o->seq,o->boot,o->seen,&s)){o->fresh=false;gate(o,false);maybe_poweroff(o,false);return;}
    if(o->boot!=s.boot){
        forget_action(o);o->click_baseline=false;o->need_stop=false;
        o->boot=s.boot;o->seen=0;o->stops_ok=true;o->have_ticket=false;
        o->accepted=false;o->pending=false;o->have_adc=false;o->have_imu=false;++o->epoch;
    }
    o->fresh=true;o->state_time=clock_us();o->last_mode=s.mode;
    if(s.sample){
        if(s.imu_fresh && (!o->have_imu || (s.imu_seq!=o->imu_seq && (uint32_t)(s.imu_seq-o->imu_seq)<0x80000000u))){
            /* Source age plus a conservative full receive reservation. */
            o->imu_time=clock_us()-11000-(int64_t)s.imu_age_ms*1000;
            o->imu_seq=s.imu_seq;o->imu_at=s.imu_at;o->have_imu=true;
            memcpy(o->acc,s.acc,sizeof o->acc);memcpy(o->gyr,s.gyr,sizeof o->gyr);
        }else if(!s.imu_fresh){o->have_imu=false;}
        if(s.adc_fresh && (!o->have_adc || (s.adc_seq!=o->adc_seq && (uint32_t)(s.adc_seq-o->adc_seq)<0x80000000u))){
            o->adc_time=clock_us()-11000-(int64_t)s.adc_age_ms*1000;o->adc_seq=s.adc_seq;o->bat_mv=s.battery_mv;o->servo_mv=s.servo_mv;
            o->current_adc=s.current_adc;o->ntc_adc=s.ntc_adc;o->vdda_mv=s.vdda_mv;
            o->calibrated=s.calibrated;o->have_adc=true;
        }else if(!s.adc_fresh){o->have_adc=false;}
    }
    o->voltage_status=s.voltage_status;
    if(s.voltage_status){
        o->requested_mv=s.requested_mv;o->saved_mv=s.saved_mv;o->voltage_flags=s.voltage_flags;
        o->voltage_seq=s.voltage_seq;o->qualifiers=s.qualifiers;
    }
    if(s.event){
        if(s.event<o->seen){o->fresh=false;gate(o,false);return;}
        if(o->seen!=s.event)++o->epoch;
        o->seen=s.event;o->stops_ok=s.stop_status==1;
    }
    if(s.flags&1)forget_action(o);else reconcile(o,&s);
    if(!(s.flags&1)){
        if((s.mode==1 || s.mode==2) && s.voltage_status && !(s.voltage_flags&16) && s.requested_mv && s.requested_mv!=s.saved_mv && clock_us()>=o->next_maintenance){
            maintenance(&o->bus,++o->seq,o->boot);
            o->next_maintenance=clock_us()+5000000;
            /* Poll again before accepting clients after the quiet interval. */
            o->fresh=false;
        }
        return;
    }
    int64_t now=clock_us();
    if(!o->pending){o->request_time=now;o->next_os=now;o->pending=true;}
    if(!o->have_ticket){
        struct ticket t;
        if(!(load_ticket(&t) && t.boot==s.boot && t.session==s.session)){
            t=(struct ticket){.boot=s.boot,.session=s.session};
            if((s.flags&2) || getrandom(t.token,16,0)!=16){
                fprintf(stderr,"r22: cannot recover armed session %u/%u\n",s.boot,s.session);
                goto os;
            }
            if(!save_ticket(&t)){perror("r22 handoff");goto os;}
        }
        o->session=t;o->have_ticket=true;
    }
    if(!(s.flags&2))send_ready(&o->bus,++o->seq,&o->session);
    else if(memcmp(s.token,o->session.token,16)){gate(o,false);goto os;}
    else if(o->accepted && !(s.flags&4))send_shutdown(&o->bus,++o->seq,&o->session,false);
os:
    maybe_poweroff(o,(s.flags&2)!=0);
}
static int listener(void){
    int fd=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
    if(fd<0)return -1;
    struct sockaddr_un addr={.sun_family=AF_UNIX};strcpy(addr.sun_path,SOCK_PATH);
    unlink(SOCK_PATH);
    if(bind(fd,(struct sockaddr*)&addr,sizeof addr)<0 || listen(fd,8)<0){close(fd);return -1;}
    return fd;
}
static void client(struct owner *o,int fd){
    char req[140],ans[360]="ERR invalid";
    struct pollfd poller={.fd=fd,.events=POLLIN};
    if(poll(&poller,1,3)<=0)return;
    int n=recv(fd,req,sizeof req-1,MSG_TRUNC);
    if(n<1||n>=(int)sizeof req||memchr(req,0,(size_t)n))return;
    req[n]=0;
    unsigned boot=0,id=0,pos=0,ticks=0,mv=0;uint64_t epoch=0;char tail;
    struct ucred peer={0};socklen_t len=sizeof peer;
    if(getsockopt(fd,SOL_SOCKET,SO_PEERCRED,&peer,&len)<0)return;
    check_actor(o);
    bool actor=o->actor_pid && o->actor_pid==peer.pid;
    bool fresh=o->fresh && clock_us()-o->state_time<50000;
    if(!strcmp(req,"STATUS")){
        int64_t age=o->have_adc?(clock_us()-o->adc_time)/1000:-1;
        snprintf(ans,sizeof ans,"OK %u %"PRIu64" %u %u %u %u %u %u %lld %u %u %u %u %u %u %u %u %u %u %u %u",
          o->boot,o->epoch,fresh,o->running && fresh,o->pending,o->seen,o->stops_ok,o->have_adc&&(age<=100),
          (long long)age,o->bat_mv,o->servo_mv,o->calibrated,o->voltage_status,
          o->requested_mv,o->saved_mv,o->voltage_seq,o->voltage_flags,o->qualifiers,o->adc_seq,o->clicks,!o->actor_pid?0:o->paused?2:1);
    }else if(!strcmp(req,"SENSORS")){
        int64_t age=o->have_imu?(clock_us()-o->imu_time)/1000:-1;
        int64_t adc_age=o->have_adc?(clock_us()-o->adc_time)/1000:-1;
        snprintf(ans,sizeof ans,"OK %u %u %u %u %lld %d %d %d %d %d %d %u %u %lld %u %u %u %u %u %u",
            o->boot,fresh&&o->have_imu&&age<=50,o->imu_seq,o->imu_at,(long long)age,
            o->acc[0],o->acc[1],o->acc[2],o->gyr[0],o->gyr[1],o->gyr[2],
            fresh&&o->have_adc&&adc_age<=100,o->adc_seq,(long long)adc_age,o->calibrated,
            o->bat_mv,o->servo_mv,o->current_adc,o->ntc_adc,o->vdda_mv);
    }else if(sscanf(req,"BEGIN %u %c",&boot,&tail)==1){
        if(!fresh || o->pending || o->actor_pid || !o->click_baseline || o->boot!=boot ||
           !o->voltage_status || !(o->qualifiers&8) || !o->stops_ok || o->need_stop){
            strcpy(ans,"ERR action unavailable");
        }else{
            int held=fcntl(fd,F_DUPFD_CLOEXEC,3);
            if(held>=0){
                o->actor_fd=held;o->actor_pid=peer.pid;o->paused=false;++o->epoch;
                strcpy(ans,"OK");
            }
        }
    }else if(sscanf(req,"MOVE %"SCNu64" %u %u %u %c",&epoch,&id,&pos,&ticks,&tail)==4){
        if(!actor || !o->running || !fresh || epoch!=o->epoch)strcpy(ans,"ERR gated");
        else if(pos<=240 && ticks>=5 && native(&o->bus,id,pos,ticks,false)==0)strcpy(ans,"OK");
        else strcpy(ans,"ERR move unconfirmed");
    }else if(sscanf(req,"POSITION %"SCNu64" %u %c",&epoch,&id,&tail)==2){
        if(!actor || !o->running || !fresh || epoch!=o->epoch)strcpy(ans,"ERR gated");
        else{int raw=native(&o->bus,id,0,0,true);
            if(raw>=0)snprintf(ans,sizeof ans,"OK %d",raw);else strcpy(ans,"ERR position");}
    }else if(sscanf(req,"IDENTIFY %"SCNu64" %u %c",&epoch,&id,&tail)==2){
        if(!actor || !o->running || !fresh || epoch!=o->epoch)strcpy(ans,"ERR gated");
        else if(identify(&o->bus,id))strcpy(ans,"OK");
        else strcpy(ans,"ERR identity");
    }else if(sscanf(req,"RELEASE %u %u %c",&boot,&id,&tail)==2){
        if(!actor || !fresh || o->pending || boot!=o->boot || !o->voltage_status || !(o->qualifiers&8))strcpy(ans,"ERR gated");
        else if(native(&o->bus,id,255,0,false)==0)strcpy(ans,"OK");
        else strcpy(ans,"ERR release unconfirmed");
    }else if(sscanf(req,"VOLTAGE %"SCNu64" %u %c",&epoch,&mv,&tail)==2){
        if(!fresh || o->pending || epoch!=o->epoch)strcpy(ans,"ERR gated");
        else if(!o->voltage_status || !(o->voltage_flags&4))strcpy(ans,"ERR regulator unarmed");
        else if(mv<7000 || mv>9300)strcpy(ans,"ERR range 7000..9300");
        else {
            uint16_t seq=(uint16_t)(o->voltage_seq+1);
            if(send_voltage(&o->bus,seq,o->boot,mv)){
                snprintf(ans,sizeof ans,"OK %u",seq);
                o->voltage_status=false; /* Resync from next STATE before another request. */
            }else strcpy(ans,"ERR transmission");
        }
    }
    (void)send(fd,ans,strlen(ans),MSG_NOSIGNAL);
}
int daemon_main(void){
    struct sigaction sa={.sa_handler=ending};sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM,&sa,NULL);sigaction(SIGINT,&sa,NULL);signal(SIGPIPE,SIG_IGN);
    umask(0077);
    if(mkdir(RUNTIME_DIR,0700)<0 && errno!=EEXIST)return 1;
    struct stat st;if(lstat(RUNTIME_DIR,&st)<0 || !S_ISDIR(st.st_mode) || st.st_uid || st.st_mode&077)return 1;
    struct owner o={0};
    if(getrandom(&o.epoch,sizeof o.epoch,0)!=sizeof o.epoch||getrandom(&o.seq,sizeof o.seq,0)!=sizeof o.seq)return 1;
    if(bus_open(&o.bus)<0){perror("r22 exclusive UART3");return 1;}
    int server=listener();if(server<0){bus_close(&o.bus);return 1;}
    while(!stop){
        update(&o);
        int64_t until=clock_us()+10000;
        do{
            int64_t left=until-clock_us();if(left<=0)break;
            struct pollfd p={.fd=server,.events=POLLIN};
            if(poll(&p,1,(int)((left+999)/1000))<=0)break;
            int c=accept4(server,NULL,NULL,SOCK_NONBLOCK|SOCK_CLOEXEC);
            if(c>=0){client(&o,c);close(c);}
        }while(!stop);
    }
    forget_action(&o);close(server);unlink(SOCK_PATH);bus_close(&o.bus);return 0;
}
