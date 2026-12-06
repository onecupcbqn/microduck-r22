#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/gpio.h>
#include <linux/serial.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/random.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include "link.h"

enum { RAIL_QUERY=9, RAIL_REPORT=10, GRANT_US=11000 };
static const uint8_t query_payload[4]={1,0,GRANT_US & 255,GRANT_US >> 8};

struct sample {
    uint32_t sequence, sample_ms, report_ms;
    uint16_t raw[5], vref_cal;
    double vdda_mv, main_mv, servo_mv;
};
struct receipt {
    uint16_t query_sequence;
    unsigned replies;
    bool valid, echo;
    struct sample sample;
};

static uint16_t u16le(const uint8_t *p) {
    return (uint16_t)(p[0] | (unsigned)p[1]<<8);
}

static uint32_t u32le(const uint8_t *p) {
    return u16le(p) | (uint32_t)u16le(p+2)<<16;
}

static void receive_frame(void *context, uint8_t src, uint8_t dst, uint8_t kind,
                          uint16_t sequence, const uint8_t *p, uint16_t size, uint32_t at) {
    (void)at;
    struct receipt *r=context;
    if (sequence!=r->query_sequence) return;
    if (src==LINK_HOST && dst==LINK_BODY && kind==RAIL_QUERY && size==sizeof query_payload &&
        !memcmp(p, query_payload, size)) {
        r->echo=true;
        return;
    }
    if (src!=LINK_BODY || dst!=LINK_HOST || kind!=RAIL_REPORT) return;
    r->replies++;
    if (size!=28 || p[0]!=1 || p[1]!=1 || u16le(p+2)!=0) return;
    struct sample s={.sequence=u32le(p+4), .sample_ms=u32le(p+8), .report_ms=u32le(p+12)};
    if (s.report_ms-s.sample_ms>30u) return;
    for (unsigned i=0;i<5;i++) {
        s.raw[i]=u16le(p+16+2*i);
        if (s.raw[i]>4095) return;
    }
    s.vref_cal=u16le(p+26);
    if (!s.vref_cal || s.vref_cal>4095 || !s.raw[4] || s.raw[0]==4095 || s.raw[1]==4095) return;
    s.vdda_mv=3000.0*s.vref_cal/s.raw[4];
    if (s.vdda_mv<2500 || s.vdda_mv>3600) return;
    s.main_mv=s.raw[0]*s.vdda_mv/4095*(122.0/22.0);
    s.servo_mv=s.raw[1]*s.vdda_mv/4095*(177.0/27.0);
    r->sample=s;
    r->valid=true;
}

static bool advanced(uint32_t current, uint32_t previous) {
    uint32_t delta=current-previous;
    return delta>0 && delta<0x80000000u;
}

static volatile sig_atomic_t stopping;
static void request_stop(int signal_number) { stopping=signal_number; }

static int64_t now_us(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC,&ts)<0) { perror("clock_gettime"); exit(1); }
    return (int64_t)ts.tv_sec*1000000+ts.tv_nsec/1000;
}

static int set_oe(int fd, bool high) {
    struct gpiohandle_data data={0};
    data.values[0]=high;
    return ioctl(fd,GPIOHANDLE_SET_LINE_VALUES_IOCTL,&data);
}

static int open_oe(void) {
    int chip=open("/dev/gpiochip3",O_RDONLY|O_CLOEXEC);
    if (chip<0) return -1;
    struct gpiochip_info info={0};
    struct gpiohandle_request line={0};
    int result=ioctl(chip,GPIO_GET_CHIPINFO_IOCTL,&info);
    if (!result && (strcmp(info.label,"gpio3") || info.lines<=1)) { errno=ENODEV; result=-1; }
    if (!result) {
        line.lines=1;
        line.lineoffsets[0]=1;
        line.flags=GPIOHANDLE_REQUEST_OUTPUT; /* default 0 = bus released */
        strcpy(line.consumer_label,"r22-voltage-read");
        result=ioctl(chip,GPIO_GET_LINEHANDLE_IOCTL,&line);
    }
    int saved=errno;
    close(chip);
    errno=saved;
    return result<0 ? -1 : line.fd;
}

static int read_frame_window(int fd, int64_t end, link_parser *parser) {
    uint8_t bytes[512];
    while (!stopping) {
        int64_t left=end-now_us();
        if (left<=0) return 0;
        struct pollfd p={.fd=fd,.events=POLLIN};
        struct timespec remaining={.tv_sec=0,.tv_nsec=left*1000};
        int poll_result=ppoll(&p,1,&remaining,NULL);
        if (poll_result<0) return -1;
        if (!poll_result) return 0;
        if (!(p.revents&POLLIN)) { errno=EIO; return -1; }
        ssize_t got=read(fd,bytes,sizeof bytes);
        if (got<0 && errno==EAGAIN) continue;
        if (got<=0) { if (!got) errno=EIO; return -1; }
        int64_t stamp=now_us();
        if (stamp>end) return 0; /* Never accept a report observed after its window. */
        for (ssize_t i=0;i<got;i++) link_feed(parser,bytes[i],(uint32_t)stamp);
    }
    errno=EINTR;
    return -1;
}

static int read_once(int fd, int oe, uint16_t sequence, struct sample *sample) {
    struct receipt r={.query_sequence=sequence};
    link_parser parser;
    link_init(&parser,receive_frame,&r);
    uint8_t frame[LINK_MAX_WIRE];
    unsigned count=link_encode(frame,sizeof frame,LINK_HOST,LINK_BODY,RAIL_QUERY,
                                sequence,query_payload,sizeof query_payload);
    if (!count) { errno=EINVAL; return -1; }
    /* Refuse an unexpectedly active bus. Normal idle time exceeds an entire grant. */
    struct pollfd input={.fd=fd,.events=POLLIN};
    int idle=poll(&input,1,12);
    if (idle<0) return -1;
    if (idle) { errno=EBUSY; return -1; }
    if (stopping || set_oe(oe,true)<0) return -1;
    int64_t ready=now_us()+45;
    while (!stopping && now_us()<ready) {}
    int64_t tx=now_us();
    ssize_t written=stopping ? -1 : write(fd,frame,count);
    bool drained=false;
    if (written==(ssize_t)count) {
        /* UART3 M1 clocks at 1 Mbps, 10 bits/byte. TEMT has been verified on this port. */
        int64_t wire_end=tx+10*count;
        while (!stopping && now_us()<wire_end) {}
        while (!stopping && now_us()<wire_end+20000) {
            int lsr=0;
            if (ioctl(fd,TIOCSERGETLSR,&lsr)<0) break;
            if (lsr&TIOCSER_TEMT) { drained=true; break; }
        }
    }
    if (set_oe(oe,false)<0) return -1;
    int64_t released=now_us();
    int64_t end=released+GRANT_US;
    bool on_time=released-tx < (int64_t)count*10+300;
    int result=drained && on_time ? read_frame_window(fd,end,&parser) : -1;
    int saved=result<0 ? (!drained ? EIO : !on_time ? ETIMEDOUT : errno) : 0;
    if (drained && !on_time)
        fprintf(stderr,"Linux sender released OE after the 300 us turnaround guard.\n");
    /* Honor the whole grant even on cancellation, so the next owner can take over. */
    struct timespec until={.tv_sec=end/1000000,.tv_nsec=(end%1000000)*1000};
    while (clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&until,NULL)==EINTR) {}
    if (result<0 || stopping) { errno=stopping ? EINTR : saved; return -1; }
    if (r.replies!=1 || !r.valid || parser.errors) {
        fprintf(stderr,"No unique fresh rail report (query=%u echo=%u replies=%u parser_errors=%u).\n",
                sequence,r.echo,r.replies,(unsigned)parser.errors);
        errno=ENODATA; return -1;
    }
    *sample=r.sample;
    return 0;
}

static int collect(int fd, int oe, unsigned count) {
    uint16_t sequence;
    if (getrandom(&sequence,sizeof sequence,0)!=sizeof sequence) { perror("query seed"); return 1; }
    struct sample previous={0};
    for (unsigned i=0;i<=count && !stopping;i++) {
        struct sample s;
        unsigned tries=0;
        while (read_once(fd,oe,sequence++,&s)<0) {
            if (stopping || errno!=ENODATA || ++tries>=3) {
                if (!stopping) perror("rail query");
                return 1;
            }
            usleep(75000); /* An entirely new query/sequence, after the old grant ends. */
        }
        if (i>0) {
            if (!advanced(s.sequence,previous.sequence) || !advanced(s.sample_ms,previous.sample_ms)) {
                fprintf(stderr,"Sample has not advanced, or U11 restarted.\n"); return 1;
            }
            printf("{\"sample_seq\":%u,\"sample_ms\":%u,\"age_at_report_ms\":%u,"
                   "\"raw\":[%u,%u,%u,%u,%u],\"vref_cal\":%u,\"vdda_mv\":%.1f,"
                   "\"sys_raw_mv_nominal\":%.1f,\"servo_pwr_mv_nominal\":%.1f,\"board_calibrated\":false}\n",
                   s.sequence,s.sample_ms,s.report_ms-s.sample_ms,s.raw[0],s.raw[1],s.raw[2],
                   s.raw[3],s.raw[4],s.vref_cal,s.vdda_mv,s.main_mv,s.servo_mv);
            fflush(stdout);
        }
        previous=s;
        if (i<count) usleep(75000);
    }
    return stopping ? 1 : 0;
}

int main(int argc,char **argv) {
    if (argc>2 || (argc==2 && (!*argv[1] || strspn(argv[1],"0123456789")!=strlen(argv[1])))) {
        fprintf(stderr,"Usage: rail-read [samples: 1..3600]\n"); return 2;
    }
    long count=argc==2 ? strtol(argv[1],NULL,10) : 10;
    if (count<1 || count>3600) { fprintf(stderr,"Sample count outside 1..3600.\n"); return 2; }
    struct sigaction sa={.sa_handler=request_stop};
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGTERM,&sa,NULL) || sigaction(SIGINT,&sa,NULL) || sigaction(SIGHUP,&sa,NULL)) return 1;
    int fd=open("/dev/ttyS3",O_RDWR|O_NOCTTY|O_CLOEXEC|O_NONBLOCK);
    if (fd<0) { perror("UART3"); return 1; }
    int result=1, oe=-1;
    bool exclusive=false, changed=false;
    struct termios original,config;
    if (flock(fd,LOCK_EX|LOCK_NB)<0 || ioctl(fd,TIOCEXCL)<0) { perror("exclusive UART3"); goto done; }
    exclusive=true;
    if (tcgetattr(fd,&original)<0) { perror("termios"); goto done; }
    oe=open_oe();
    if (oe<0) { perror("gpio3:1"); goto done; }
    config=original;
    cfmakeraw(&config);
    config.c_cflag&=~(CSIZE|PARENB|CSTOPB|CRTSCTS);
    config.c_cflag|=CS8|CREAD|CLOCAL;
    config.c_cc[VMIN]=1;
    config.c_cc[VTIME]=0;
    if (cfsetispeed(&config,B1000000) || cfsetospeed(&config,B1000000) || tcsetattr(fd,TCSANOW,&config)) {
        perror("UART3 1M 8N1"); goto done;
    }
    changed=true;
    if (tcflush(fd,TCIFLUSH)<0) { perror("initial RX flush"); goto done; }
    result=collect(fd,oe,(unsigned)count);
done:
    if (oe>=0) { if (set_oe(oe,false)<0) { perror("release OE"); result=1; } close(oe); }
    if (changed && tcsetattr(fd,TCSANOW,&original)<0) { perror("restore termios"); result=1; }
    if (exclusive && ioctl(fd,TIOCNXCL)<0) { perror("release UART3"); result=1; }
    close(fd);
    return result;
}
