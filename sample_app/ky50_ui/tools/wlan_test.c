/* Host-only pure state / file tests. Never start host networking. */
#define main wlan_agent_main
#include "../wlan_agent.c"
#undef main
#include <assert.h>

int main(void)
{
    struct wlan_ap ap;
    assert(!decode_ssid(&ap,"\\xe4\\xb8\\xad\\xe6\\x96\\x87\\\\\\\""));
    assert(!strcmp(ap.name,"中文\\\"") && !strcmp(ap.hex,"e4b8ade696875c22"));
    assert(!decode_ssid(&ap,"a\\x00\\n\\t") && !strcmp(ap.name,"a???"));
    assert(!decode_ssid(&ap,"\\xff") && !strcmp(ap.name,"?"));
    assert(decode_ssid(&ap,"\\xa") && decode_ssid(&ap,"\\x00\\x00"));
    assert(decode_ssid(&ap,"012345678901234567890123456789012"));
    char list[]="bssid / frequency / signal level / flags / ssid\n"
        "01:02:03:04:05:06\t2437\t-72\t[WPA2-PSK-CCMP][ESS]\tHome\n"
        "02:02:03:04:05:06\t2412\t-80\t[ESS]\tGuest\n"
        "03:02:03:04:05:06\t2462\t-45\t[WPA2-PSK+SAE-CCMP][ESS]\tHome\n"
        "04:02:03:04:05:06\t2462\t-10\t[WPA2-EAP-CCMP][ESS]\tOffice\n"
        "04:02:03:04:05:06\t2462\t-20\t[WPA2-SAE-CCMP][ESS]\tOther\n"
        "04:02:03:04:05:06\t2462\t-20\t[ESS]\t\n"
        "04:02:03:04:05:06\t2462\t-20\t[ESS]\ttruncated";
    parse_scan(list);
    assert(view.count==4 && view.ap[0].security==WLAN_OTHER && view.ap[1].security==WLAN_OTHER);
    assert(view.ap[2].security==WLAN_PSK && view.ap[2].dbm==-45 && view.ap[3].security==WLAN_OPEN);
    char data[8192]={0};
    for(int i=0;i<80;i++)snprintf(data+strlen(data),sizeof(data)-strlen(data),
        "00:11:22:33:44:55\t2437\t%d\t[ESS]\tAP-%d\n",i-100,i);
    parse_scan(data);
    assert(view.count==WLAN_MAX && view.ap[0].dbm==-21 && view.ap[WLAN_MAX-1].dbm==-20-WLAN_MAX);
    assert(!wlan_valid_pass("1234567") && !wlan_valid_pass("1234567\n"));
    char key[65];memset(key,'f',64);key[64]=0;
    assert(wlan_valid_pass(key));key[0]='x';assert(!wlan_valid_pass(key));
    key[63]=0;assert(wlan_valid_pass(key));
    struct wlan_request r={.cmd=WLAN_JOIN,.pass="in put $()\\;\""};
    assert(!decode_ssid(&r.ap,"test ' \" $(ignored)"));
    r.ap.security=WLAN_PSK;
    struct profile a,b;
    assert(!make_profile(&a,&r) && strlen(a.psk)==64 && !store_profile(&a));
    struct stat st;
    assert(!stat(WLAN_FILE,&st) && (st.st_mode&0777)==0600);
    assert(!load_profile(&b) && same(&a.ap,&b.ap) && !strcmp(a.psk,b.psk));
    char contents[256]={0};
    FILE *f=fopen(WLAN_FILE,"r");assert(f && fread(contents,1,sizeof(contents),f)>0);
    fclose(f);assert(!strstr(contents,r.pass));
    r.ap.security=WLAN_OPEN;
    assert(!make_profile(&a,&r) && !store_profile(&a) && !load_profile(&b) && !b.psk[0] && same(&a.ap,&b.ap));
    f=fopen(WLAN_FILE,"w");assert(f);fputs("ff\nbad\n",f);fclose(f);
    assert(load_profile(&b));
    assert(!unlink(WLAN_FILE) && !rmdir(WLAN_DIR));
    puts("PASS Wi-Fi SSID decoding, signal order, deduplication, security, password and profile handling");
    return 0;
}
