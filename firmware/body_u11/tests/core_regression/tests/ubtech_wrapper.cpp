#include "UbtechProtocol.h"
#include <cstring>
extern "C" int ub_move(uint8_t *out,int id,int angle,int ms){
    if(id<1||id>240||angle<0||angle>240||ms<100||ms>5100)return 0;
    auto f=ubtech::makeMoveFrame(static_cast<uint8_t>(id),static_cast<uint8_t>(angle),static_cast<uint8_t>((ms+19)/20),0);
    out[0]=0;std::memcpy(out+1,f.bytes,10);return 11;
}
extern "C" int ub_query(uint8_t *out,int id,int position){
    if(id<1||id>240)return 0;
    auto f=position?ubtech::makeJimuReadPositionFrame(static_cast<uint8_t>(id)):ubtech::makeFirmwareQueryFrame(static_cast<uint8_t>(id));
    out[0]=0;std::memcpy(out+1,f.bytes,10);return 11;
}
extern "C" int ub_valid(const uint8_t *p){return ubtech::isValidFrame(p);}
extern "C" int ub_stop(uint8_t *out,int id){
    if(id<1||id>240)return 0;
    auto f=ubtech::makeStopFrame(static_cast<uint8_t>(id));
    out[0]=0;std::memcpy(out+1,f.bytes,10);return 11;
}
extern "C" void ub_frame(uint8_t *out,int id,int cmd,int a,int b,int c,int d,int firmware){
    auto f=ubtech::makeFrame(id,cmd,a,b,c,d);if(firmware){f.bytes[0]=0xfc;f.bytes[1]=0xcf;}std::memcpy(out,f.bytes,10);
}
