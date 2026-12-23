/* Synthetic nl80211 records only. This test never opens a wireless device. */
#include "../factory_wifi.c"
#include <assert.h>

static void record(struct wifi_result *r, int dbm, unsigned age, const char *name)
{
    struct { struct nlmsghdr h; char data[160]; } msg={.h={.nlmsg_len=NLMSG_HDRLEN+NLA_HDRLEN}};
    struct nlattr *bss=(void *)msg.data;
    int32_t mbm=dbm*100;
    unsigned char ie[34]={0};
    assert(strlen(name)<=32);
    ie[1]=strlen(name);
    memcpy(ie+2,name,ie[1]);
    put_attr(&msg.h,NL80211_BSS_SEEN_MS_AGO,&age,4);
    put_attr(&msg.h,NL80211_BSS_SIGNAL_MBM,&mbm,4);
    put_attr(&msg.h,NL80211_BSS_INFORMATION_ELEMENTS,ie,ie[1]+2);
    bss->nla_len=msg.h.nlmsg_len-NLMSG_HDRLEN;
    parse_bss(r,bss);
    bss->nla_len=3;
    parse_bss(r,bss);
}

int main(void)
{
    struct wifi_result r={0};
    record(&r,-21,60000,"stale");
    assert(r.count==0);
    record(&r,-74,160,"weak");
    record(&r,-46,140,"lab\nssid");
    record(&r,-63,120,"weaker");
    assert(r.count==3 && r.dbm==-46 && !strcmp(r.ssid,"lab?ssid"));
    record(&r,-42,80,"");
    assert(r.count==4 && r.dbm==-42 && !*r.ssid);
    record(&r,-38,30,"01234567890123456789012345678901");
    assert(r.count==5 && strlen(r.ssid)==32);
    puts("PASS nl80211 BSS selection, stale scans, hidden SSID, control characters and size limits");
    return 0;
}
