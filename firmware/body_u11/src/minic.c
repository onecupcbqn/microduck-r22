#include <stddef.h>
#include <stdint.h>
/* Compile without LTO: compiler-emitted late libc calls must resolve too. */
void *memcpy(void *to,const void *from,size_t n){uint8_t *d=to;const uint8_t *s=from;while(n--)*d++=*s++;return to;}
void *memset(void *to,int v,size_t n){uint8_t *d=to;while(n--)*d++=(uint8_t)v;return to;}
int memcmp(const void *a,const void *b,size_t n){const uint8_t *p=a,*q=b;while(n--){if(*p!=*q)return *p-*q;++p;++q;}return 0;}
