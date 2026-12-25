/* Read-only NFS probe: simulate staging and the RAM recheck using an
 * anonymous memory file. No PID 1 signals, mount or MTD access. */
#define _GNU_SOURCE
#include "online.h"
#include "trust.h"
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

int main(int argc,char **argv)
{
    if(argc!=4 || strlen(argv[3])!=64)return 2;
    uint32_t current=strtoul(argv[2],NULL,10);
    int src=open(argv[1],O_RDONLY);
    int fd=memfd_create("ky50-staging",MFD_CLOEXEC);
    assert(src>=0 && fd>=0);
    assert(copy_zip(src,fd,NULL)==OK);
    close(src);
    struct bundle b;
    assert(!check_bundle(fd,ky_public_key,current,&b,NULL,NULL));
    assert(!strcmp(b.id,argv[3]) && b.version==current+1);
    struct stat st;
    assert(!fstat(fd,&st));
    unsigned char *zip=mmap(NULL,st.st_size,PROT_READ,MAP_PRIVATE,fd,0);
    assert(zip!=MAP_FAILED);
    close(fd);
    const unsigned char *boot=zip+KY_PAYLOAD_OFFSET;
    assert(!memcmp(boot,"\xd0\x0d\xfe\xed",4));
    assert(!memcmp(boot+b.root.start,"UBI#",4));
    printf("PASS RAM %u -> %u size=%lu id=%s\n",current,b.version,(unsigned long)st.st_size,b.id);
    assert(!munmap(zip,st.st_size));
    return 0;
}
