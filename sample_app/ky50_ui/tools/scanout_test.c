#include "scanout.h"
#include "pixels.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    enum { splash=1, a=2, b=3, c=4 };
    Scanout s={0};
    assert(scanout_busy(s,a,a)); /* hot restart with stale DISP address */
    assert(!scanout_busy(s,splash,a));
    scanout_sent(&s,a);
    assert(scanout_busy(s,splash,a));
    assert(!scanout_busy(s,a,b));
    scanout_sent(&s,b);
    assert(!scanout_busy(s,a,c));
    scanout_sent(&s,c);
    /* All three are busy. The display has yet to retire a or latch b. */
    for(unsigned i=a;i<=c;i++)assert(scanout_busy(s,a,i));
    assert(!scanout_busy(s,b,a));
    assert(scanout_busy(s,b,b));
    assert(scanout_busy(s,b,c));
    assert(!scanout_busy(s,c,b)); /* VO may also drop b and go straight to c */
    assert(!scanout_busy(s,c,a));

    /* Every visible byte must be independent of the previous VB contents. */
    uint8_t rgb[480*3], x[1472], y[1472];
    uint32_t ui[480];
    memset(x,0,sizeof x);
    memset(y,255,sizeof y);
    for(unsigned i=0;i<sizeof rgb;i++)rgb[i]=(uint8_t)(i*13);
    for(unsigned i=0;i<480;i++)ui[i]=(i<<24)|0xabcd12;
    pixels_blend(x,rgb,ui,480);
    pixels_blend(y,rgb,ui,480);
    assert(!memcmp(x,y,sizeof rgb));
    for(unsigned i=sizeof rgb;i<sizeof x;i++)assert(x[i]==0 && y[i]==255);
    puts("scanout guard and full-width RGB blend OK");
}
