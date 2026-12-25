#include "flash.h"
#include "trust.h"
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

/* Regular files only, inject a bad block and different cut points. */
static int fail_after=-1;
int erase(const struct flash *f,unsigned off)
{
    if(fail_after==0)return -1;
    if(fail_after>0)--fail_after;
    assert(!f->bad[off/KY_ERASE] && off<f->size);
    unsigned char buf[KY_ERASE];
    memset(buf,255,sizeof(buf));
    return pwrite(f->fd,buf,KY_ERASE,off)!=KY_ERASE;
}

static struct flash fake(unsigned size)
{
    char tmp[]="/tmp/ky-nand-XXXXXX";
    struct flash f={.size=size,.good=size-KY_ERASE,.fd=mkstemp(tmp)};
    assert(f.fd>=0 && !unlink(tmp) && !ftruncate(f.fd,size));
    f.bad[1]=1;
    return f;
}

static void cut(unsigned point,const struct bundle *b,const unsigned char *data)
{
    struct flash root=fake(0x4600000),boot=fake(0x800000),state=fake(KY_REQ_SIZE);
    struct pending p;
    assert(prepare_request(&state,b->version-1,b)==OK);
    assert(!read_request(&state,&p) && !p.locked && p.copies==5);
    assert(prepare_request(&state,b->version-1,b)==E_COMMIT);
    struct bundle other=*b;
    other.id[0]^=1;
    assert(install_images(&state,&boot,&root,&other,data,NULL)==E_CHANGED);
    unsigned saved=root.good;
    root.good=0;
    assert(install_images(&state,&boot,&root,b,data,NULL)==E_LAYOUT);
    root.good=saved;
    fail_after=point;
    int rc=install_images(&state,&boot,&root,b,data,NULL);
    assert(rc==E_WRITE || rc==E_COMMIT);
    assert(!read_request(&state,&p) && p.copies && p.locked);
    fail_after=-1;
    assert(!install_images(&state,&boot,&root,b,data,NULL));
    assert(!matches(&boot,&b->boot) && !matches(&root,&b->root));
    assert(!read_request(&state,&p) && !p.copies);
    char zero=0;
    assert(pwrite(root.fd,&zero,1,0)==1 && matches(&root,&b->root)==E_READBACK);
    char c;
    assert(pread(root.fd,&c,1,KY_ERASE)==1 && !c);
    close(root.fd);close(boot.fd);close(state.fd);
    printf("PASS cut after %u eraseblocks, bad blocks, recovery and readback\n",point);
}

int main(int argc,char **argv)
{
    assert(argc==2);
    int fd=open(argv[1],O_RDONLY);
    assert(fd>=0);
    struct bundle b;
    unsigned char *data=NULL;
    int rc=check_bundle(fd,ky_public_key,1,&b,NULL,&data);
    if(rc)fprintf(stderr,"check_bundle failed rc=%d\n",rc);
    assert(!rc && data);
    assert(b.root.start==b.boot.size);
    struct stat st;
    assert(!fstat(fd,&st));
    unsigned char *zip=mmap(NULL,st.st_size,PROT_READ,MAP_PRIVATE,fd,0);
    assert(zip!=MAP_FAILED && !memcmp(zip+KY_PAYLOAD_OFFSET,data,b.boot.size+b.root.size));
    close(fd);
    struct flash state=fake(KY_REQ_SIZE);
    struct pending p;
    assert(prepare_request(&state,b.version,&b)==E_COMMIT);
    assert(!prepare_request(&state,b.version-1,&b));
    assert(!read_request(&state,&p) && p.copies && !p.locked);
    assert(!clear_request(&state) && !read_request(&state,&p) && !p.copies);
    close(state.fd);
    cut(0,&b,zip+KY_PAYLOAD_OFFSET);
    cut(80,&b,zip+KY_PAYLOAD_OFFSET);
    assert(!munmap(zip,st.st_size));
    cut(560,&b,data);
    cut(623,&b,data);
    free(data);
    return 0;
}
