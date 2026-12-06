#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include "transport.h"
static int xfer(struct bus *b,uint8_t w[11],uint8_t *rep,unsigned resv,const char *tag){
    w[9]=0;for(unsigned i=3;i<9;i++)w[9]+=w[i];
    uint8_t rx[128];int n=bus_transfer(b,w,11,rx,sizeof rx,resv);
    printf("%-8s tx:",tag);for(int i=1;i<11;i++)printf(" %02x",w[i]);printf(" | rx:");for(int i=0;i<n;i++)printf(" %02x",rx[i]);
    int p=n>=11&&!memcmp(rx,w,11)?11:n>=10&&!memcmp(rx,w+1,10)?10:-1;
    if(p<0){printf(" [echo BAD]\n");return -1;}
    n-=p;memcpy(rep,rx+p,n);printf(" [reply %d]\n",n);return n;
}
static int valid(const uint8_t *a,int n,uint8_t h0,uint8_t h1,uint8_t id){
    if(n!=10||a[0]!=h0||a[1]!=h1||a[2]!=id||a[9]!=0xed)return 0;
    uint8_t s=0;for(int i=2;i<8;i++)s+=a[i];return s==a[8];
}
/* returns 1 + fills fw on clean identify reply, 0 on silence, -1 on garbage */
static int ident(struct bus *b,uint8_t id,uint8_t fw[4]){
    uint8_t w[11]={0,0xfc,0xcf,id,1,0,0,0,0,0,0xed},a[128];
    int n=xfer(b,w,a,5000,"IDENT");
    if(n==0)return 0;
    if(n>0&&valid(a,n,0xfc,0xcf,id)&&a[3]==0xaa){memcpy(fw,a+4,4);return 1;}
    return -1;
}
int main(int c,char**v){
    if(c!=4||strcmp(v[3],"SINGLE")){fprintf(stderr,"usage: servoid OLD NEW SINGLE\n");return 2;}
    int old=atoi(v[1]),nw=atoi(v[2]);
    if(old<1||old>240||nw<1||nw>240||old==nw)return 2;
    struct bus b;if(bus_open(&b)<0){perror("bus_open");return 1;}
    uint8_t fw[4],fw2[4];int rc=1;
    for(int k=0;k<3;k++){
        int r=ident(&b,old,k?fw2:fw);usleep(20000);
        if(r!=1||(k&&memcmp(fw,fw2,4))){printf("ABORT: ID %d reply not clean/consistent (more than one servo?) -- no write\n",old);goto out;}
    }
    printf("ID %d firmware: %02x %02x %02x %02x\n",old,fw[0],fw[1],fw[2],fw[3]);
    if(ident(&b,nw,fw2)!=0){printf("ABORT: ID %d already answers -- no write\n",nw);goto out;}
    usleep(20000);
    {uint8_t w[11]={0,0xfa,0xaf,old,0xcd,0,nw,0,0,0,0xed},a[128];
     int n=xfer(&b,w,a,60000,"CHANGEID");
     printf("change ack=%d\n",n>0&&valid(a,n,0xfa,0xaf,old)&&a[3]==0xaa);}
    usleep(200000);
    int rn=ident(&b,nw,fw2);usleep(20000);
    uint8_t fw3[4];int ro=ident(&b,old,fw3);
    if(rn==1&&ro==0&&!memcmp(fw,fw2,4)){printf("IDCHANGE OK %d -> %d\n",old,nw);rc=0;}
    else printf("IDCHANGE UNKNOWN new=%d old=%d -- do NOT retry blindly\n",rn,ro);
out:
    bus_close(&b);return rc;
}
