#include "fixed_math.h"
uint32_t fixed_muldiv16(uint32_t value,uint16_t multiplier,uint32_t divisor,bool nearest){
    uint32_t base=(value/divisor)*multiplier;
    uint32_t part=value%divisor,q=0,r=0;
    for(uint32_t bit=0x8000u;bit;bit>>=1){
        q<<=1;r<<=1;if(multiplier&bit)r+=part;
        if(r>=divisor){r-=divisor;++q;}
        if(r>=divisor){r-=divisor;++q;}
    }
    return base+q+(nearest&&r>=(divisor+1u)/2u);
}
