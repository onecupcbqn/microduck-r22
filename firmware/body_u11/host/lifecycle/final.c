#define _GNU_SOURCE
#include "lifecycle.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <unistd.h>

/* Per-execution boot ID plus volatile /run and a live U11 nonce bind the late handoff. */
struct record {char machine_boot_id[36]; struct ticket t;};
static bool bootid(char id[36]){
    int fd=open("/proc/sys/kernel/random/boot_id",O_RDONLY|O_CLOEXEC);
    if(fd<0)return false;
    ssize_t n=read(fd,id,36);close(fd);return n==36;
}
bool save_ticket(const struct ticket *t){
    struct record r={.t=*t};if(!bootid(r.machine_boot_id))return false;
    char tmp[]=RUNTIME_DIR "/session.XXXXXX";
    int fd=mkstemp(tmp);if(fd<0)return false;
    bool ok=write(fd,&r,sizeof r)==sizeof r && fsync(fd)==0;
    if(close(fd)<0)ok=false;
    if(ok)ok=rename(tmp,TICKET_PATH)==0;
    if(!ok)unlink(tmp);
    return ok;
}
bool load_ticket(struct ticket *t){
    int fd=open(TICKET_PATH,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if(fd<0)return false;
    struct record r;struct stat sb;char boot[36];
    bool ok=fstat(fd,&sb)==0 && S_ISREG(sb.st_mode) && !sb.st_uid && !(sb.st_mode&077) &&
        sb.st_size==sizeof r && read(fd,&r,sizeof r)==sizeof r && bootid(boot) &&
        !memcmp(boot,r.machine_boot_id,sizeof boot) && r.t.boot && r.t.session;
    close(fd);if(ok)*t=r.t;return ok;
}
static bool ro_option(const char *list){
    while(*list){size_t n=strcspn(list,",\n");if(n==2 && !strncmp(list,"ro",2))return true;
        list+=n;if(*list!=',')break;++list;}
    return false;
}
static bool volatile_fs(const char *fs){
    static const char *const names[]={"tmpfs","ramfs","devtmpfs","proc","sysfs","devpts","cgroup","cgroup2",
        "securityfs","debugfs","tracefs","configfs","bpf","mqueue","hugetlbfs","fusectl","autofs",
        "binfmt_misc","rpc_pipefs","nsfs"};
    for(size_t i=0;i<sizeof names/sizeof names[0];i++)if(!strcmp(fs,names[i]))return true;
    return false;
}
bool storage_safe(const char *mountinfo,const char *swaps){
    FILE *f=fopen(swaps,"re");if(!f)return false;
    char *buf=NULL;size_t cap=0;
    bool ok=getline(&buf,&cap,f)>0 && !strncmp(buf,"Filename",8);
    if(getline(&buf,&cap,f)>=0 || ferror(f))ok=false;
    fclose(f);free(buf);buf=NULL;cap=0;
    if(!ok || !(f=fopen(mountinfo,"re")))return false;
    bool root=false;
    while(ok && getline(&buf,&cap,f)>0){
        char *sep=strstr(buf," - ");if(!sep){ok=false;break;}
        *sep=0;char *save=NULL;
        char *field=strtok_r(buf," ",&save);
        for(unsigned i=1;i<5 && field;++i)field=strtok_r(NULL," ",&save);
        if(!field){ok=false;break;}
        bool is_root=!strcmp(field,"/");
        const char *opts=strtok_r(NULL," ",&save);
        char *fs=strtok_r(sep+3," ",&save);char *src=strtok_r(NULL," ",&save);
        char *super=strtok_r(NULL," \n",&save);
        if(!opts||!fs||!src||!super){ok=false;break;}
        if(is_root)root=true;
        if(is_root || !volatile_fs(fs)){
            if(!ro_option(opts)||!ro_option(super)){ok=false;break;}
        }
    }
    if(ferror(f))ok=false;
    fclose(f);free(buf);return ok&&root;
}
int final_exchange(struct bus *bus,const struct ticket *t){
    uint16_t seq;if(getrandom(&seq,sizeof seq,0)!=sizeof seq)return 1;
    /* The new file descriptor owns UART/OE exclusively. Reacquire live session,
     * including READY/ACK recovery when the daemon exited during poweroff. */
    for(unsigned try=0;try<12;try++){
        struct state s;
        if(!get_state(bus,++seq,t->boot,0,&s)){delay_us(5000);continue;}
        if(s.boot!=t->boot || s.session!=t->session || !(s.flags&1) ||
           s.reason!=2 || !s.event)return 1;
        if(!(s.flags&2)){send_ready(bus,++seq,t);continue;}
        if(memcmp(t->token,s.token,16))return 1;
        if(!(s.flags&4)){send_shutdown(bus,++seq,t,false);continue;}
        /* Do not poll again: U11 requires a final uninterrupted quiet interval. */
        bool sent=false;
        for(unsigned j=0;j<2;j++){
            if(send_shutdown(bus,++seq,t,true))sent=true;
            delay_us(1500);
        }
        delay_us(30000);return sent?0:1;
    }
    return 1;
}
int late_poweroff(void){
    char path[512];
    ssize_t n=readlink("/proc/1/exe",path,sizeof path-1);if(n<=0)return 1;
    path[n]=0;const char *base=strrchr(path,'/');
    if(!base || strcmp(base+1,"systemd-shutdown"))return 1;
    struct ticket t;
    if(!load_ticket(&t))return 0; /* ordinary host-only poweroff */
    if(access("/run/initramfs/shutdown",X_OK)==0){
        fputs("r22: later initramfs shutdown stage exists; retain power\n",stderr);return 1;
    }
    if(!storage_safe("/proc/self/mountinfo","/proc/swaps")){
        fputs("r22: writable storage, swap or unknown mount state; retain power\n",stderr);return 1;
    }
    /* All regular storage is already read-only here. */
    sync();
    if(!storage_safe("/proc/self/mountinfo","/proc/swaps"))return 1;
    struct bus bus;if(bus_open(&bus)<0)return 1;
    delay_us(12000);
    int result=final_exchange(&bus,&t);bus_close(&bus);return result;
}
