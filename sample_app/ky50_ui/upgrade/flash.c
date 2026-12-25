#include "flash.h"
#include <fcntl.h>
#include <mtd/mtd-user.h>
#include <openssl/evp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>
#include <zlib.h>

_Static_assert(sizeof(struct ky_request)==84,"U-Boot request ABI");
#ifndef KY_TEST
static int attr(unsigned which,const char *key,char s[32])
{
    char path[80];
    snprintf(path,sizeof(path),"/sys/class/mtd/mtd%u/%s",which,key);
    FILE *fp=fopen(path,"r");
    if(!fp)return -1;
    int ok=fscanf(fp,"%31s",s)==1;
    fclose(fp);
    return ok?0:-1;
}

/* No partition numbers, device paths or offsets come from removable media. */
int open_flash(struct flash *f,enum partition which,int writeable)
{
    static const struct {const char *name;unsigned off,size;} map[]={
        [BOOT]={"BOOT",0x280000,0x800000},[ROOT]={"ROOTFS",0xb20000,0x4600000},
        [REC]={"RECOVERY",KY_REC_OFFSET,KY_REC_SIZE},[STATE]={"UPSTATE",KY_REQ_OFFSET,KY_REQ_SIZE}
    };
    *f=(struct flash){.fd=-1};
    if(which!=BOOT && which!=ROOT && which!=REC && which!=STATE)return E_LAYOUT;
#ifdef KY_RECOVERY
    if(writeable && which==REC)return E_LAYOUT;
#else
    if(writeable && which!=STATE)return E_LAYOUT;
#endif
    char s[32];
    if(attr(which,"name",s) || strcmp(s,map[which].name) ||
       attr(which,"offset",s) || strtoul(s,NULL,10)!=map[which].off)return E_LAYOUT;
    snprintf(s,sizeof(s),"/dev/mtd%u",which);
    int fd=open(s,(writeable?O_RDWR:O_RDONLY)|O_CLOEXEC|O_NOFOLLOW|O_SYNC);
    if(fd<0)return E_LAYOUT;
    struct stat st;
    struct mtd_info_user m;
    if(fstat(fd,&st) || !S_ISCHR(st.st_mode) || major(st.st_rdev)!=90 ||
       minor(st.st_rdev)!=2u*which || ioctl(fd,MEMGETINFO,&m) || m.type!=MTD_NANDFLASH ||
       m.erasesize!=KY_ERASE || m.writesize!=KY_PAGE || m.size!=map[which].size)goto bad;
    for(unsigned i=0;i<m.size/KY_ERASE;i++){
        int64_t off=i*KY_ERASE;
        int ret=ioctl(fd,MEMGETBADBLOCK,&off);
        if(ret<0)goto bad;
        f->bad[i]=ret!=0;
        if(!ret)f->good+=KY_ERASE;
    }
    f->fd=fd;f->size=m.size;
    return OK;
bad:
    close(fd);
    return E_LAYOUT;
}

static int erase(const struct flash *f,unsigned off)
{
    struct erase_info_user op={off,KY_ERASE};
    return ioctl(f->fd,MEMERASE,&op);
}
#else
extern int erase(const struct flash *,unsigned);
#endif

/* Character MTD writes are synchronous. Verify from the device, not the input
 * file or a block-device cache. Linux and U-Boot both skip bad eraseblocks. */
int matches(const struct flash *f,const struct image *img)
{
    unsigned char buf[16384],digest[32];
    EVP_MD_CTX *ctx=EVP_MD_CTX_new();
    unsigned done=0;
    int rc=E_READBACK;
    if(!ctx || EVP_DigestInit_ex(ctx,EVP_sha256(),NULL)!=1)goto out;
    for(unsigned off=0;off<f->size && done<img->size;off+=sizeof(buf)){
        if(f->bad[off/KY_ERASE])continue;
        unsigned n=img->size-done;
        if(n>sizeof(buf))n=sizeof(buf);
        if(pread(f->fd,buf,n,off)!=(ssize_t)n || EVP_DigestUpdate(ctx,buf,n)!=1)goto out;
        done+=n;
    }
    if(done==img->size && EVP_DigestFinal_ex(ctx,digest,NULL)==1 && !memcmp(digest,img->sha,32))
        rc=OK;
out:
    EVP_MD_CTX_free(ctx);
    return rc;
}

static int page_write(const struct flash *f,unsigned off,const unsigned char *page)
{
    unsigned char check[KY_PAGE];
    return pwrite(f->fd,page,KY_PAGE,off)!=KY_PAGE ||
           pread(f->fd,check,KY_PAGE,off)!=KY_PAGE || memcmp(page,check,KY_PAGE);
}

int clear_request(const struct flash *f)
{
    if(f->size!=KY_REQ_SIZE)return E_LAYOUT;
    for(unsigned i=0;i<f->size/KY_ERASE;i++)
        if(!f->bad[i] && erase(f,i*KY_ERASE))return E_COMMIT;
    return OK;
}

/* Page 0 holds the request. Any programming of page 1 makes it mandatory
 * to finish recovery. Neither page is rewritten without erasing the block. */
int read_request(const struct flash *f,struct pending *p)
{
    unsigned char page[KY_PAGE];
    memset(p,0,sizeof(*p));
    for(unsigned i=0;i<f->size/KY_ERASE;i++){
        if(f->bad[i])continue;
        unsigned off=i*KY_ERASE;
        if(pread(f->fd,page,KY_PAGE,off)!=KY_PAGE)return E_COMMIT;
        struct ky_request req;
        memcpy(&req,page,sizeof(req));
        if(memcmp(req.magic,KY_REQ_MAGIC,8) ||
           req.crc!=crc32(0,page,offsetof(struct ky_request,crc)))continue;
        if(p->copies && memcmp(&req,&p->req,sizeof(req)))return E_COMMIT;
        p->req=req;
        p->copies|=1u<<i;
        if(pread(f->fd,page,KY_PAGE,off+KY_PAGE)!=KY_PAGE)return E_COMMIT;
        for(unsigned j=0;j<KY_PAGE;j++)if(page[j]!=0xff){p->locked|=1u<<i;break;}
    }
    return OK;
}

int prepare_request(struct flash *state,uint32_t current,const struct bundle *b)
{
    struct pending before;
    if(state->good<2*KY_ERASE || read_request(state,&before) || before.copies ||
       b->version<=current || strlen(b->id)!=64)return E_COMMIT;
    if(clear_request(state))return E_COMMIT;
    struct ky_request req={.magic=KY_REQ_MAGIC,.current=current,.target=b->version};
    memcpy(req.id,b->id,64);
    req.crc=crc32(0,(const unsigned char *)&req,offsetof(struct ky_request,crc));
    unsigned char page[KY_PAGE];
    memset(page,0xff,sizeof(page));
    memcpy(page,&req,sizeof(req));
    unsigned copies=0;
    for(unsigned i=0;i<state->size/KY_ERASE && copies<2;i++){
        if(state->bad[i])continue;
        if(page_write(state,i*KY_ERASE,page))break;
        copies++;
    }
    struct pending p;
    if(copies==2 && !read_request(state,&p) && !p.locked &&
       __builtin_popcount(p.copies)==2 && !memcmp(&p.req,&req,sizeof(req)))return OK;
    clear_request(state);
    return E_COMMIT;
}

#if defined(KY_RECOVERY) || defined(KY_TEST)
static int program(struct flash *f,const struct image *img,const unsigned char *src,
                   progress_fn progress,unsigned start,unsigned span)
{
    unsigned char *block=malloc(KY_ERASE);
    if(!block)return E_SYSTEM;
    unsigned pos=0;
    int rc=E_WRITE;
    /* Also erase the tail of a smaller image, especially stale UBI headers. */
    for(unsigned off=0;off<f->size;off+=KY_ERASE){
        if(f->bad[off/KY_ERASE])continue;
        if(erase(f,off))goto out;
        unsigned n=img->size-pos;
        if(n){
            if(n>KY_ERASE)n=KY_ERASE;
            unsigned len=(n+KY_PAGE-1)&~(KY_PAGE-1);
            memcpy(block,src+pos,n);
            memset(block+n,0xff,len-n);
            if(pwrite(f->fd,block,len,off)!=(ssize_t)len)goto out;
            pos+=n;
        }
        if(progress)progress(start+(off+KY_ERASE)*span/f->size);
    }
    if(pos==img->size)rc=matches(f,img);
out:
    free(block);
    return rc;
}

int install_images(struct flash *state,struct flash *boot,struct flash *root,
                   const struct bundle *b,const unsigned char *cache,progress_fn progress)
{
    struct pending p;
    if(read_request(state,&p) || !p.copies || !cache ||
       p.req.target!=b->version || p.req.current>=b->version || memcmp(p.req.id,b->id,64))
        return E_CHANGED;
    if(root->size!=0x4600000 || boot->size!=0x800000 ||
       root->good<b->root.size || boot->good<b->boot.size)return E_LAYOUT;
    /* A cut during final marker erasure may leave just one valid copy. */
    if(p.locked && !matches(root,&b->root) && !matches(boot,&b->boot))
        return clear_request(state);
    if(__builtin_popcount(p.copies)<2)return E_COMMIT;
    unsigned char lock[KY_PAGE]={0};
    for(unsigned i=0;i<KY_REQ_SIZE/KY_ERASE;i++)
        if(((p.copies & ~p.locked)>>i)&1u)
            if(page_write(state,i*KY_ERASE+KY_PAGE,lock))return E_COMMIT;
    struct pending check;
    if(read_request(state,&check) || check.locked!=p.copies ||
       memcmp(&check.req,&p.req,sizeof(p.req)))return E_COMMIT;
    int rc=program(root,&b->root,cache+b->root.start,progress,30,48);
    if(!rc)rc=program(boot,&b->boot,cache,progress,81,15);
    if(!rc)rc=clear_request(state);
    return rc;
}
#endif
