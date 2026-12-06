#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <stdlib.h>
#include "transport.h"
static void q(struct bus *b,const char *what,uint8_t w[11]){
    for(unsigned i=3;i<9;i++)w[9]+=w[i];
    uint8_t rx[128];int n=bus_transfer(b,w,11,rx,sizeof rx,5000);
    printf("%-10s id=%2u tx:",what,w[3]);for(int i=1;i<11;i++)printf(" %02x",w[i]);
    printf(" | n=%d rx:",n);for(int i=0;i<n;i++)printf(" %02x",rx[i]);
    int p=n>=11&&!memcmp(rx,w,11)?11:n>=10&&!memcmp(rx,w+1,10)?10:-1;
    printf("  [echo=%s reply_len=%d]\n",p<0?"BAD":"ok",p<0?-1:n-p);
}
int main(int c,char**v){
    struct bus b;if(bus_open(&b)<0){perror("bus_open");return 1;}
    int lo=c>1?atoi(v[1]):1,hi=c>2?atoi(v[2]):40;
    for(unsigned id=lo;id<=(unsigned)hi;id++){
        
        uint8_t idf[11]={0,0xfc,0xcf,id,1,0,0,0,0,0,0xed};q(&b,"IDENTIFY",idf);usleep(5000);
    }
    bus_close(&b);return 0;
}
