#ifndef DUCK_LINK_CANDIDATE_H
#define DUCK_LINK_CANDIDATE_H
#include <stdint.h>
#define LINK_MAX_PAYLOAD 104u
#define LINK_MAX_RAW (8u+LINK_MAX_PAYLOAD+4u)
#define LINK_MAX_WIRE (2u*LINK_MAX_RAW+3u)
enum {LINK_HOST=1,LINK_BODY=2};
enum {LINK_POLL=1,LINK_STATE=2,LINK_READY=3,LINK_ACK=4,LINK_FINAL=5};
typedef void (*link_callback)(void *,uint8_t,uint8_t,uint8_t,uint16_t,const uint8_t *,uint16_t,uint32_t);
typedef struct {
    uint8_t raw[LINK_MAX_RAW],state,half; /* first member; parser alignment >=4 */
    uint16_t length;
    uint32_t last_byte_us,frames,errors;
    link_callback receive;void *user;
} link_parser;
void link_init(link_parser *,link_callback,void *);
void link_feed(link_parser *,uint8_t,uint32_t);
void link_reset(link_parser *);
uint16_t link_encode(uint8_t *,uint16_t,uint8_t,uint8_t,uint8_t,uint16_t,const uint8_t *,uint16_t);
#endif
