/* Host/board read-only package diagnostic. No MTD, mount or reboot operations. */
#include "package.h"
#include "trust.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
int main(int argc,char **argv)
{
    if(argc!=3)return E_SYSTEM;
    int fd=open(argv[1],O_RDONLY);
    if(fd<0)return E_MISSING;
    struct bundle b;
    int rc=check_bundle(fd,ky_public_key,strtoul(argv[2],NULL,10),&b,NULL,NULL);
    printf("KY50 verify rc=%d version=%u boot=%u rootfs=%u\n",rc,b.version,b.boot.size,b.root.size);
    close(fd);
    return rc;
}
