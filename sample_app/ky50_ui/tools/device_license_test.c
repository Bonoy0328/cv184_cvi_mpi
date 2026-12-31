/* Host-only test. Use a private working directory and never contact the SDK service. */
#include "device_license.h"
#include <assert.h>
#include <fcntl.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

enum { LAN=1, WLAN=2 };
static int link_up,ipv4,writable,valid;
int __wrap_socket(int domain,int type,int protocol)
{
    assert(domain==AF_INET && type==(SOCK_DGRAM|SOCK_CLOEXEC) && !protocol);
    return open("/dev/null",O_RDONLY|O_CLOEXEC);
}
int ui_carrier(const char *path)
{
    int bit=!strcmp(path,"/sys/class/net/eth0/carrier")?LAN:WLAN;
    assert(bit==LAN || !strcmp(path,"/sys/class/net/wlan0/carrier"));
    return !!(link_up&bit);
}
int __wrap_ioctl(int fd,unsigned long request,...)
{
    (void)fd;
    va_list args;va_start(args,request);
    struct ifreq *ifr=va_arg(args,struct ifreq *);
    va_end(args);
    int bit=!strcmp(ifr->ifr_name,"eth0")?LAN:WLAN;
    assert(request==SIOCGIFADDR && (bit==LAN || !strcmp(ifr->ifr_name,"wlan0")));
    if(!(ipv4&bit))return -1;
    ((struct sockaddr_in *)&ifr->ifr_addr)->sin_addr.s_addr=htonl(0xc0000201);
    return 0;
}
int __wrap_access(const char *path,int mode)
{
    assert(!strcmp(path,KY50_LICENSE_DIR) && mode==W_OK);
    return writable?0:-1;
}
int handpose_license_valid(void){return valid;}
static enum license_state finish(uint64_t now)
{
    enum license_state s=LICENSE_REQUESTING;
    for(int i=0;i<200 && s==LICENSE_REQUESTING;i++) {
        usleep(5000);
        s=license_poll(now+i*5,0);
    }
    return s;
}
static void install_fixture(const char *body)
{
    FILE *f=fopen("device_authorize","w");assert(f);
    fprintf(f,"#!/bin/sh\n[ \"$#\" = 1 ] && [ \"$1\" = 1 ] || exit 2\necho invoked >> calls\n%s\n",body);
    assert(!fclose(f) && !chmod("device_authorize",0700));
}
int main(void)
{
    char tmp[]="/tmp/ky50-lic-test-XXXXXX";
    assert(mkdtemp(tmp) && !chdir(tmp));
    assert(license_poll(1,0)==LICENSE_REQUIRED);
    assert(license_poll(2,1)==LICENSE_NO_NETWORK);
    link_up=LAN;
    assert(license_poll(3,1)==LICENSE_NO_NETWORK);
    link_up=WLAN;ipv4=LAN; /* stale Ethernet address, Wi-Fi awaiting DHCP */
    assert(license_poll(4,1)==LICENSE_NO_NETWORK);
    ipv4=WLAN;
    assert(license_poll(5,1)==LICENSE_FAILED);
    writable=1;
    assert(license_poll(6,1)==LICENSE_FAILED); /* no utility */
    install_fixture("exit 0");
    assert(license_poll(99,0)!=LICENSE_REQUESTING); /* no auto-submit */
    assert(license_poll(100,1)==LICENSE_REQUESTING);
    assert(finish(10000)==LICENSE_FAILED); /* exit 0, key still invalid */
    assert(license_poll(14500,0)==LICENSE_REQUIRED);
    link_up=LAN|WLAN; /* only Wi-Fi has an address */
    assert(license_poll(14501,1)==LICENSE_REQUESTING);
    link_up=0;
    assert(finish(14502)==LICENSE_NO_NETWORK);
    link_up=ipv4=LAN;
    install_fixture("exec sleep 60");
    assert(license_poll(15000,1)==LICENSE_REQUESTING);
    struct stat calls;
    for(int i=0;i<200 && (stat("calls",&calls) || calls.st_size<24);i++)usleep(5000);
    assert(license_poll(15100,1)==LICENSE_REQUESTING);
    assert(license_poll(60001,0)==LICENSE_TIMEOUT);
    assert(waitpid(-1,NULL,WNOHANG)==-1);
    install_fixture("exit 0");
    link_up=ipv4=LAN|WLAN;
    assert(license_poll(60002,1)==LICENSE_REQUESTING);
    link_up=ipv4=WLAN;
    assert(finish(60100)==LICENSE_FAILED); /* still online after unplugging ETH */
    assert(license_poll(62000,1)==LICENSE_REQUESTING);
    valid=1;
    assert(finish(62001)==LICENSE_VERIFIED);
    assert(license_poll(63000,1)==LICENSE_VERIFIED);
    FILE *f=fopen("calls","r");assert(f);
    char line[32];int count=0;
    while(fgets(line,sizeof(line),f))count++;
    assert(count==5);fclose(f);
    unlink("calls");unlink("device_authorize");
    assert(!chdir("/") && !rmdir(tmp));
    puts("PASS Ethernet, Wi-Fi, DHCP, dual link, link loss, storage, SDK argv, single request, timeout, revalidation");
    return 0;
}
