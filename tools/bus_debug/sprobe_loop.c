#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/ioctl.h>
#include <linux/gpio.h>
#include <linux/serial.h>
#include <asm/termbits.h>
static long us(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1000000L+t.tv_nsec/1000;}
int main(void){
  int fd=open("/dev/ttyS3",O_RDWR|O_NOCTTY|O_NONBLOCK);
  struct termios2 t;ioctl(fd,TCGETS2,&t);
  t.c_iflag=0;t.c_oflag=0;t.c_lflag=0;t.c_cflag=CS8|CREAD|CLOCAL|BOTHER;t.c_ispeed=t.c_ospeed=1000000;
  t.c_cc[VMIN]=0;t.c_cc[VTIME]=0;ioctl(fd,TCSETS2,&t);
  int chip=open("/dev/gpiochip3",O_RDWR);
  struct gpiohandle_request rq;memset(&rq,0,sizeof rq);
  rq.lineoffsets[0]=1;rq.lines=1;rq.flags=GPIOHANDLE_REQUEST_OUTPUT;strcpy(rq.consumer_label,"sprobe");
  if(ioctl(chip,GPIO_GET_LINEHANDLE_IOCTL,&rq)<0){perror("gpio");return 1;}
  struct gpiohandle_data on={{1}},off={{0}};
  unsigned char tests[6][3]={{0xfc,14,1},{0xfc,15,1},{0xfa,14,3},{0xfa,15,3},{0xfa,14,0xf1},{0xfa,15,0xf1}};
  for(int rep=0;rep<1800;rep++)for(int k=0;k<1;k++){
    unsigned char w[11]={0,tests[k][0],tests[k][0]==0xfc?0xcf:0xaf,tests[k][1],tests[k][2]==0xf1?1:tests[k][2],tests[k][2]==0xf1?0xff:0,0,0,0,0,0xed};
    unsigned s=0;for(int i=3;i<9;i++)s+=w[i];w[9]=s&0xff;
    ioctl(fd,TCFLSH,TCIOFLUSH);
    ioctl(rq.fd,GPIOHANDLE_SET_LINE_VALUES_IOCTL,&on);
    write(fd,w,11);
    long t0=us();unsigned lsr=0;
    while(!(lsr&TIOCSER_TEMT)&&us()-t0<2000)ioctl(fd,TIOCSERGETLSR,&lsr);
    ioctl(rq.fd,GPIOHANDLE_SET_LINE_VALUES_IOCTL,&off);
    long tr=us();
    unsigned char b[256];int n=0;long first=-1,last=-1;
    while(us()-tr<10000){int r=read(fd,b+n,sizeof b-n);if(r>0){if(first<0)first=us()-tr;last=us()-tr;n+=r;}}
    printf("%s id%d cmd%02x release@%ldus rx(%d) first+%ld last+%ld:",w[1]==0xfc?"IDENT":"FAFA",w[3],w[4]|(w[5]==0xff?0x100:0),tr-t0,n,first,last);
    for(int i=0;i<n;i++)printf(" %02x",b[i]);printf("\n");fflush(stdout);
    usleep(100000);
  }
  return 0;
}
