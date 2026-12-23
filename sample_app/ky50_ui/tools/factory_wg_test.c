#include "../kernel/wiegand.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
    unsigned char bits[WG_MAX];
    unsigned id;
    assert(wg_encode(bits,26,0x1000000) < 0);
    assert(wg_decode(bits,35,&id) < 0);
    for (int n=26;n<=34;n+=8) {
        unsigned cases[]={0,1,WG_TEST_ID,n==26?0xffffffU:0xffffffffU};
        for (int k=0;k<4;k++) {
            assert(!wg_encode(bits,n,cases[k]));
            assert(!wg_decode(bits,n,&id) && id==cases[k]);
            if (id == WG_TEST_ID) {
                const char *wire=n==26?"00000000000110000001110011":"0000000000000000000110000001110011";
                for (int i=0;i<n;i++) assert(bits[i]==wire[i]-'0');
            }
            for (int i=0;i<n;i++) {
                bits[i]^=1;
                assert(wg_decode(bits,n,&id)==-2);
                bits[i]^=1;
            }
        }
    }
    puts("PASS WG26/34 wire order, range, parity, all single-bit errors");
    return 0;
}
