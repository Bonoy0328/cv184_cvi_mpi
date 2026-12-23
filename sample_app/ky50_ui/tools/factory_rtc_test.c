#include "../factory_rtc.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>

int main(void)
{
    struct factory_rtc_sample a,b;
    uint8_t last[] = {0,0,0x59,0x59,0x23,0x31,4,0x12,0x26};
    uint8_t first[] = {0,0,0,0,0,1,5,1,0x27};
    assert(!factory_rtc_decode(last,&a));
    assert(!factory_rtc_decode(first,&b));
    assert(a.year==2026 && a.month==12 && a.second==59);
    assert(factory_rtc_elapsed(&a,&b)==1);
    assert(factory_rtc_elapsed(&b,&a)==-1);
    assert(factory_rtc_elapsed(&a,&a)==0);
    last[5]=0x29;last[7]=0x02;
    assert(factory_rtc_decode(last,&a)==-EBADMSG);
    last[8]=0x28;
    assert(!factory_rtc_decode(last,&a));
    first[7]=0x03;first[8]=0x28;
    assert(!factory_rtc_decode(first,&b) && factory_rtc_elapsed(&a,&b)==1);
    first[0]=0x20;first[2]=0x80;
    assert(!factory_rtc_decode(first,&b) && b.stopped && b.invalid);
    first[2]=0x1a;
    assert(factory_rtc_decode(first,&b)==-EBADMSG);
    first[2]=0;first[4]=0x24;
    assert(factory_rtc_decode(first,&b)==-EBADMSG);
    puts("PASS RTC BCD, leap day, year rollover, status flags");
    return 0;
}
