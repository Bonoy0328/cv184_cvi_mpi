/* Active, wildcard scan of the on-board RTL8189FTV. No association, DHCP,
 * saved networks, credentials or changes to the Ethernet default route. */
#include "factory_wifi.h"
#include <errno.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <linux/genetlink.h>
#include <linux/nl80211.h>
#include <net/if.h>
#include <poll.h>
#include <stdint.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

struct scan {
    int fd, family, group;
    unsigned ifindex;
    const atomic_int *cancel;
    struct wifi_result *result;
};

static int64_t ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return (int64_t)ts.tv_sec*1000 + ts.tv_nsec/1000000;
}

#define DATA(a) ((void *)((char *)(a)+NLA_HDRLEN))
#define SIZE(a) ((int)(a)->nla_len-NLA_HDRLEN)
#define EACH_ATTR(a,p,left) for (struct nlattr *a=(p); \
    (left)>=NLA_HDRLEN && (a)->nla_len>=NLA_HDRLEN && (a)->nla_len<=(left); \
    (left)-=NLA_ALIGN((a)->nla_len), a=(void *)((char *)a+NLA_ALIGN((a)->nla_len)))

static struct nlattr *find(void *data,int len,int type)
{
    EACH_ATTR(a,data,len)
        if ((a->nla_type & NLA_TYPE_MASK)==type) return a;
    return NULL;
}

static unsigned number(struct nlattr *a)
{
    unsigned n=0;
    if (a && (SIZE(a)==2 || SIZE(a)==4)) memcpy(&n,DATA(a),SIZE(a));
    return n;
}

static int family_info(struct scan *s,void *data,int len)
{
    s->family=number(find(data,len,CTRL_ATTR_FAMILY_ID));
    struct nlattr *groups=find(data,len,CTRL_ATTR_MCAST_GROUPS);
    if (!groups || !s->family) return -ENOENT;
    int left=SIZE(groups);
    EACH_ATTR(g,DATA(groups),left) {
        struct nlattr *name=find(DATA(g),SIZE(g),CTRL_ATTR_MCAST_GRP_NAME);
        if (name && SIZE(name)==5 && !memcmp(DATA(name),"scan",5)) {
            s->group=number(find(DATA(g),SIZE(g),CTRL_ATTR_MCAST_GRP_ID));
            if (s->group) return 0;
        }
    }
    return -ENOENT;
}

static void parse_bss(struct wifi_result *r,struct nlattr *bss)
{
    if (!bss) return;
    void *p=DATA(bss);
    int len=SIZE(bss);
    struct nlattr *signal=find(p,len,NL80211_BSS_SIGNAL_MBM);
    struct nlattr *ie=find(p,len,NL80211_BSS_INFORMATION_ELEMENTS);
    struct nlattr *age=find(p,len,NL80211_BSS_SEEN_MS_AGO);
    if (!signal || SIZE(signal)!=4 || !ie || number(age)>10000) return;
    int dbm=(int32_t)number(signal)/100;
    if (r->count++ && dbm<=r->dbm) return;
    r->dbm=dbm;
    r->ssid[0]=0;
    const unsigned char *ptr=DATA(ie);
    for (int n=SIZE(ie); n>=2 && ptr[1]<=n-2; ) {
        int size=ptr[1];
        if (!ptr[0] && size<=32) {
            /* SSIDs are arbitrary octets. Never pass control bytes to LVGL. */
            for (int i=0;i<size;i++)
                r->ssid[i]=(ptr[2+i]>=32 && ptr[2+i]<127)?ptr[2+i]:'?';
            r->ssid[size]=0;
            return;
        }
        n-=size+2;
        ptr+=size+2;
    }
}

static void put_attr(struct nlmsghdr *h,int type,const void *value,int len)
{
    struct nlattr *a=(void *)((char *)h+h->nlmsg_len);
    a->nla_type=type;
    a->nla_len=NLA_HDRLEN+len;
    memcpy(DATA(a),value,len);
    h->nlmsg_len+=NLA_ALIGN(a->nla_len);
}

enum phase { FAMILY=1, TRIGGER, RESULTS };
static int query(struct scan *s,enum phase phase,unsigned timeout)
{
    struct {
        struct nlmsghdr h;
        struct genlmsghdr g;
        char attrs[64];
    } req={
        .h={.nlmsg_len=NLMSG_LENGTH(GENL_HDRLEN),.nlmsg_seq=phase,
            .nlmsg_type=phase==FAMILY?GENL_ID_CTRL:s->family,
            .nlmsg_flags=NLM_F_REQUEST|(phase==RESULTS?NLM_F_DUMP:0)},
        .g={.version=1,.cmd=phase==FAMILY?CTRL_CMD_GETFAMILY:
            phase==TRIGGER?NL80211_CMD_TRIGGER_SCAN:NL80211_CMD_GET_SCAN}
    };
    if (phase==FAMILY) put_attr(&req.h,CTRL_ATTR_FAMILY_NAME,"nl80211",8);
    else {
        put_attr(&req.h,NL80211_ATTR_IFINDEX,&s->ifindex,sizeof(s->ifindex));
        if (phase==TRIGGER) {
            struct nlattr wildcard={.nla_type=1,.nla_len=NLA_HDRLEN};
            put_attr(&req.h,NL80211_ATTR_SCAN_SSIDS|NLA_F_NESTED,&wildcard,sizeof(wildcard));
        }
    }
    struct sockaddr_nl peer={.nl_family=AF_NETLINK};
    if (sendto(s->fd,&req,req.h.nlmsg_len,0,(void *)&peer,sizeof(peer))<0) return -errno;
    int64_t deadline=ms()+timeout;
    while (ms()<deadline) {
        if (atomic_load(s->cancel)) return -ECANCELED;
        struct pollfd pfd={.fd=s->fd,.events=POLLIN};
        int rc=poll(&pfd,1,100);
        if (rc<0 && errno!=EINTR) return -errno;
        if (rc<=0) continue;
        uint32_t buf[8192];
        socklen_t addrlen=sizeof(peer);
        int bytes=recvfrom(s->fd,buf,sizeof(buf),MSG_TRUNC,(void *)&peer,&addrlen);
        if (bytes<0) return -errno;
        if (peer.nl_pid) continue;
        if (bytes>(int)sizeof(buf)) return -EOVERFLOW;
        for (struct nlmsghdr *h=(void *)buf;bytes>0 && NLMSG_OK(h,(unsigned)bytes);h=NLMSG_NEXT(h,bytes)) {
            if (h->nlmsg_seq!=(unsigned)phase && !(phase==TRIGGER && !h->nlmsg_seq)) continue;
            if (h->nlmsg_flags & NLM_F_DUMP_INTR) return -EAGAIN;
            if (h->nlmsg_type==NLMSG_ERROR || h->nlmsg_type==NLMSG_DONE) {
                int err=0;
                if (NLMSG_PAYLOAD(h,0)>=sizeof(err)) memcpy(&err,NLMSG_DATA(h),sizeof(err));
                if (err || h->nlmsg_type==NLMSG_DONE) return err;
                continue;
            }
            if (h->nlmsg_type!=req.h.nlmsg_type || h->nlmsg_len<NLMSG_LENGTH(GENL_HDRLEN)) continue;
            struct genlmsghdr *g=NLMSG_DATA(h);
            void *attrs=(char *)g+GENL_HDRLEN;
            int len=NLMSG_PAYLOAD(h,GENL_HDRLEN);
            if (phase==FAMILY) return family_info(s,attrs,len);
            if (number(find(attrs,len,NL80211_ATTR_IFINDEX))!=s->ifindex) continue;
            if (phase==TRIGGER) {
                if (g->cmd==NL80211_CMD_NEW_SCAN_RESULTS) return 0;
                if (g->cmd==NL80211_CMD_SCAN_ABORTED) return -EINTR;
            } else parse_bss(s->result,find(attrs,len,NL80211_ATTR_BSS));
        }
    }
    return -ETIMEDOUT;
}

#define WIFI_HOST "/sys/bus/platform/devices/4320000.wifi-sd/mmc_host"

/* The KY50 has one dedicated SDIO Wi-Fi controller. Use its actual mmc
 * number, independent of whether the kernel also registered an SD slot. */
static int host_name(char *name, size_t size)
{
    DIR *hosts=opendir(WIFI_HOST);
    if (!hosts) return 0;
    struct dirent *entry;
    int found=0;
    while ((entry=readdir(hosts))) {
        size_t n=strlen(entry->d_name);
        if (n<=3 || n>=size || strncmp(entry->d_name,"mmc",3) ||
            strspn(entry->d_name+3,"0123456789")!=n-3) continue;
        memcpy(name,entry->d_name,n+1);
        found=1;
        break;
    }
    closedir(hosts);
    return found;
}

static unsigned function_id(int fd, const char *key)
{
    int f=openat(fd,key,O_RDONLY|O_CLOEXEC);
    if (f<0) return 0;
    char value[16];
    ssize_t n=read(f,value,sizeof(value)-1);
    close(f);
    unsigned id=0;
    if (n>0) { value[n]=0; sscanf(value,"%x",&id); }
    return id;
}

void factory_wifi_state(struct wifi_state *s)
{
    char host[16];
    *s=(struct wifi_state){.host=host_name(host,sizeof(host)),
        .loaded=access("/sys/module/8189fs",F_OK)==0,
        .wlan=if_nametoindex("wlan0")!=0};
    if (!s->host) return;
    DIR *bus=opendir("/sys/bus/sdio/devices");
    if (!bus) return;
    size_t len=strlen(host);
    struct dirent *entry;
    while ((entry=readdir(bus))) {
        const char *name=entry->d_name;
        if (strncmp(name,host,len) || name[len]!=':') continue;
        int fd=openat(dirfd(bus),name,O_DIRECTORY|O_RDONLY|O_CLOEXEC);
        if (fd<0) continue;
        s->present=1;
        s->bound=!faccessat(fd,"driver",F_OK,0);
        s->vendor=function_id(fd,"vendor");
        s->device=function_id(fd,"device");
        close(fd);
        if (s->bound) break;
    }
    closedir(bus);
}

/* The read-only card check in the vendor rescan path can also drop a
 * stale unbound function. Do not touch a bound device or the SD0 pads. */
static int wait_for_radio(const atomic_int *cancel)
{
    struct wifi_state state;
    factory_wifi_state(&state);
    if (state.wlan) return 0;
    if (state.bound) return -ENXIO;
    char host[16], path[128];
    if (!host_name(host,sizeof(host))) return -ENODEV;
    snprintf(path,sizeof(path),WIFI_HOST "/%s/rescan",host);
    int fd=open(path,O_WRONLY|O_CLOEXEC);
    if (fd<0) return -errno;
    int rc=-ECANCELED;
    if (!atomic_load(cancel)) {
        ssize_t written=write(fd,"1",1);
        rc=written<0?-errno:written==1?0:-EIO;
    }
    close(fd);
    if (rc) return rc;
    for (int i=0;i<30;i++) {
        if (atomic_load(cancel)) return -ECANCELED;
        usleep(50000);
        if (if_nametoindex("wlan0")) return 0;
    }
    factory_wifi_state(&state);
    return state.wlan?0:state.present?-ENXIO:-ENODEV;
}

int factory_wifi_scan(struct wifi_result *result,const atomic_int *cancel)
{
    struct scan s={.ifindex=if_nametoindex("wlan0"),.result=result,.cancel=cancel};
    *result=(struct wifi_result){0};
    if (!s.ifindex) {
        int err=wait_for_radio(cancel);
        if (err) return err;
        s.ifindex=if_nametoindex("wlan0");
        if (!s.ifindex) return -ENODEV;
    }
    int ctl=socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC,0);
    if (ctl<0) return -errno;
    struct ifreq dev={.ifr_name="wlan0"};
    int rc=ioctl(ctl,SIOCGIFFLAGS,&dev);
    int raised=0;
    if (rc<0) { rc=-errno; goto done; }
    if (!(dev.ifr_flags & IFF_UP)) {
        dev.ifr_flags |= IFF_UP;
        if (ioctl(ctl,SIOCSIFFLAGS,&dev)<0) { rc=-errno; goto done; }
        raised=1;
    }
    s.fd=socket(AF_NETLINK,SOCK_RAW|SOCK_CLOEXEC,NETLINK_GENERIC);
    if (s.fd<0) { rc=-errno; goto done; }
    rc=query(&s,FAMILY,1500);
    if (!rc && setsockopt(s.fd,SOL_NETLINK,NETLINK_ADD_MEMBERSHIP,&s.group,sizeof(s.group))<0)
        rc=-errno;
    if (!rc) rc=query(&s,TRIGGER,9000);
    if (!rc) rc=query(&s,RESULTS,2000);
    close(s.fd);
done:
    if (raised) {
        dev.ifr_flags &= ~IFF_UP;
        if (ioctl(ctl,SIOCSIFFLAGS,&dev)<0 && !rc) rc=-errno;
    }
    close(ctl);
    return rc;
}
