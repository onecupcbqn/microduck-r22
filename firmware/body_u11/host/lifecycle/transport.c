#define _GNU_SOURCE
#include "transport.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/gpio.h>
#include <linux/serial.h>
#include <poll.h>
#include <stdbool.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#include <stdlib.h>
int64_t clock_us(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t)<0) abort();
    return (int64_t)t.tv_sec*1000000+t.tv_nsec/1000;
}
void delay_us(unsigned us) {
    struct timespec t={us/1000000,(long)(us%1000000)*1000};
    while(nanosleep(&t,&t)<0 && errno==EINTR){}
}
static int drive(int fd, bool enable) {
    struct gpiohandle_data d={0}; d.values[0]=enable;
    return ioctl(fd,GPIOHANDLE_SET_LINE_VALUES_IOCTL,&d);
}
int bus_open(struct bus *b) {
    int fd=open("/dev/ttyS3",O_RDWR|O_NONBLOCK|O_NOCTTY|O_CLOEXEC);
    if(fd<0) return -1;
    bool exclusive=false, configured=false;
    int oe=-1,chip=-1,lsr;
    if(flock(fd,LOCK_EX|LOCK_NB)<0 || ioctl(fd,TIOCEXCL)<0) goto failed;
    exclusive=true;
    if(tcgetattr(fd,&b->previous)<0 || ioctl(fd,TIOCSERGETLSR,&lsr)<0) goto failed;
    chip=open("/dev/gpiochip3",O_RDONLY|O_CLOEXEC);
    struct gpiochip_info info={0};
    if(chip<0 || ioctl(chip,GPIO_GET_CHIPINFO_IOCTL,&info)<0) goto failed;
    if(strcmp(info.label,"gpio3") || info.lines<=1){errno=ENODEV;goto failed;}
    struct gpiohandle_request line={0}; line.lines=1; line.lineoffsets[0]=1;
    line.flags=GPIOHANDLE_REQUEST_OUTPUT; strcpy(line.consumer_label,"r22-body");
    if(ioctl(chip,GPIO_GET_LINEHANDLE_IOCTL,&line)<0) goto failed;
    oe=line.fd; close(chip); chip=-1;
    struct termios t=b->previous;
    cfmakeraw(&t); t.c_cflag &= ~(CSTOPB|CRTSCTS|PARENB|CSIZE);t.c_cflag|=CLOCAL|CREAD|CS8;
    t.c_cc[VMIN]=1; t.c_cc[VTIME]=0;
    if(cfsetispeed(&t,B1000000)<0 || cfsetospeed(&t,B1000000)<0 || tcsetattr(fd,TCSANOW,&t)<0) goto failed;
    configured=true;
    if(tcflush(fd,TCIFLUSH)<0) goto failed;
    b->fd=fd; b->oe=oe; return 0;
failed: {
    int e=errno;
    if(oe>=0) close(oe);
    if(chip>=0) close(chip);
    if(configured) tcsetattr(fd,TCSANOW,&b->previous);
    if(exclusive) ioctl(fd,TIOCNXCL);
    close(fd); errno=e; return -1;
}}
void bus_close(struct bus *b) {
    drive(b->oe,false); close(b->oe);
    tcsetattr(b->fd,TCSANOW,&b->previous); ioctl(b->fd,TIOCNXCL); close(b->fd);
}
/* One owner holds a complete reservation, including any stops sent by U11.
 * The late hook also opens an exclusive descriptor and waits for bus silence. */
int bus_transfer(struct bus *b,const uint8_t *wire,size_t bytes,uint8_t *received,
                 size_t capacity,unsigned reservation_us) {
    struct pollfd p={.fd=b->fd,.events=POLLIN};
    if(tcflush(b->fd,TCIFLUSH)<0 || poll(&p,1,1)!=0 || drive(b->oe,true)<0) return -1;
    int64_t t=clock_us(); while(clock_us()-t<45){}
    t=clock_us(); bool tx=write(b->fd,wire,bytes)==(ssize_t)bytes;
    int64_t last=t+(int64_t)bytes*10;
    while(tx && clock_us()<last){}
    bool empty=false;
    while(tx && clock_us()<last+2000){
        int lsr;
        if(ioctl(b->fd,TIOCSERGETLSR,&lsr)<0) break;
        if(lsr&TIOCSER_TEMT){empty=true;break;}
    }
    if(drive(b->oe,false)<0) return -1;
    int64_t released=clock_us();
    int64_t end=released+reservation_us;
    bool good=empty && (reservation_us!=11000 || released<=last+300);
    size_t n=0;
    while(clock_us()<end){
        int64_t remaining=end-clock_us(); if(remaining<=0)break;
        struct timespec span={0,remaining*1000};
        int r=ppoll(&p,1,&span,NULL);
        if(r<0 && errno==EINTR) continue;
        if(!r)break;
        if(r<0 || !(p.revents&POLLIN)){good=false;break;}
        uint8_t tmp[256];ssize_t got=read(b->fd,tmp,sizeof tmp);
        if(got<0 && errno==EAGAIN)continue;
        if(got<=0){good=false;break;}
        if(n+(size_t)got>capacity || clock_us()>end){good=false;continue;}
        memcpy(received+n,tmp,got); n+=got;
    }
    int64_t left=end-clock_us();
    if(left>0)delay_us((unsigned)left);
    return good?(int)n:-1;
}
