/* Board-side smoke test from a staged runtime, never print SSIDs or keys. */
#include "wlan.h"
#include <stdio.h>
#include <unistd.h>
int main(void)
{
    struct wlan_status s={0};
    if(!access(WLAN_FILE,F_OK))return 2;
    if(wlan_send(&(struct wlan_request){.cmd=WLAN_SCAN}))return 3;
    for(int i=0;i<150;i++) {
        usleep(100000);
        if(wlan_poll(&s)) {
            printf("scan=%d count=%d error=%d\n",s.scanning,s.count,s.error);
            if(s.error || (s.count && !s.scanning))break;
        }
    }
    wlan_exit();
    return !s.count || s.error;
}
