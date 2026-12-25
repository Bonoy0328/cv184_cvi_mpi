#include "package.h"
#include <openssl/evp.h>
#include <openssl/sha.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

/* The signed region is a fixed binary record, never an executable script.
 * The only allowed ZIP member is stored uncompressed, with no extra fields. */
struct manifest {
    char model[32];
    uint32_t abi, version, boot_size, root_size;
    unsigned char boot_sha[32], root_sha[32];
};
_Static_assert(sizeof(struct manifest)==112 && __BYTE_ORDER__==__ORDER_LITTLE_ENDIAN__,
               "KY50 package wire format");
_Static_assert(KY_PAYLOAD_OFFSET==38+sizeof(struct manifest)+64,"ZIP payload offset");

static uint32_t u32(const unsigned char *s)
{
    uint32_t n;
    memcpy(&n,s,4);
    return n;
}

static int verify(const unsigned char *key,const unsigned char *sig,const struct manifest *m)
{
    EVP_PKEY *pub=EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519,NULL,key,32);
    EVP_MD_CTX *ctx=EVP_MD_CTX_new();
    int valid=pub && ctx && EVP_DigestVerifyInit(ctx,NULL,NULL,NULL,pub)==1 &&
              EVP_DigestVerify(ctx,sig,64,(const unsigned char *)m,sizeof(*m))==1;
    EVP_MD_CTX_free(ctx);
    EVP_PKEY_free(pub);
    return valid;
}

static int container(int fd,uint32_t size,uint32_t *crc)
{
    unsigned char local[38],end[76];
    /* Compare the two headers and the single-entry central directory. */
    if(pread(fd,local,sizeof(local),0)!=sizeof(local) ||
       pread(fd,end,sizeof(end),38+size)!=sizeof(end))return E_DISK;
    if(memcmp(local,"PK\003\004\024\0\0\0\0\0\0\0\041\0",14) ||
       u32(local+18)!=size || u32(local+22)!=size ||
       memcmp(local+26,"\010\0\0\0ky50.bin",12) ||
       memcmp(end,"PK\001\002\024\003",6) || memcmp(local+4,end+6,26) ||
       memcmp(end+32,"\0\0\0\0\0\0\0\0\244\201\0\0\0\0ky50.bin",22) ||
       memcmp(end+54,"PK\005\006\0\0\0\0\001\0\001\0\066\0\0\0",16) ||
       u32(end+70)!=size+38 || end[74] || end[75])return E_FORMAT;
    *crc=u32(local+14);
    return OK;
}

int check_bundle(int fd,const unsigned char pub[32],uint32_t current,struct bundle *b,
                 progress_fn progress,unsigned char **cache)
{
    static const char model[32]="KY50-CV1842HP-K13-K15-NAND-v1";
    struct stat st;
    struct manifest m;
    unsigned char sig[64],hash[32],*buf=NULL;
    uint32_t expected;
    memset(b,0,sizeof(*b));
    if(cache)*cache=NULL;
    if(fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_size<4096 ||
       st.st_size>72*1024*1024)return E_FORMAT;
    int rc=container(fd,st.st_size-114,&expected);
    if(rc)return rc;
    if(pread(fd,&m,sizeof(m),38)!=sizeof(m) ||
       pread(fd,sig,64,38+sizeof(m))!=64)return E_DISK;
#if defined(KY_RECOVERY) && !defined(KY_ONLINE)
    puts("KY50 recovery verifying signature");
    if(progress)progress(0);
#endif
    if(!verify(pub,sig,&m))return E_SIGNATURE;
    if(memcmp(m.model,model,32) || m.abi!=KY_ABI)return E_BOARD;
    if(m.version<=current)return E_VERSION;
    if(m.boot_size<4096 || m.boot_size>7u*1024*1024 ||
       m.root_size<3*KY_ERASE || m.root_size>64u*1024*1024 ||
       m.root_size%KY_ERASE || (uint64_t)st.st_size!=114+sizeof(m)+64+m.boot_size+m.root_size)
        return E_FORMAT;
    if(!SHA256((unsigned char *)&m,sizeof(m),hash))return E_SYSTEM;
    /* Both boot environments must produce the same 64 bytes on NAND. */
    static const char hex[]="0123456789abcdef";
    for(unsigned i=0;i<sizeof(hash);i++){
        b->id[2*i]=hex[hash[i]>>4];
        b->id[2*i+1]=hex[hash[i]&15];
    }
    b->id[64]=0;
    uint32_t crc=crc32(0,(unsigned char *)&m,sizeof(m));
    crc=crc32(crc,sig,sizeof(sig));
    b->version=m.version;
    b->boot.size=m.boot_size;
    b->root.size=m.root_size;
    b->root.start=m.boot_size;
    memcpy(b->boot.sha,m.boot_sha,32);
    memcpy(b->root.sha,m.root_sha,32);
    const uint32_t total=m.boot_size+m.root_size;
    buf=malloc(cache?total:KY_ERASE);
    if(!buf)return E_SYSTEM;
#if defined(KY_RECOVERY) && !defined(KY_ONLINE)
    puts("KY50 recovery checking BOOT and ROOTFS");
    if(progress)progress(1);
#endif
    rc=E_DIGEST;
    for(int k=0;k<2;k++){
        struct image *img=k?&b->root:&b->boot;
        EVP_MD_CTX *ctx=EVP_MD_CTX_new();
        if(!ctx || EVP_DigestInit_ex(ctx,EVP_sha256(),NULL)!=1){
            EVP_MD_CTX_free(ctx);rc=E_SYSTEM;goto done;
        }
        for(uint32_t at=0;at<img->size;at+=KY_ERASE){
            uint32_t off=img->start+at,n=img->size-at;
            if(n>KY_ERASE)n=KY_ERASE;
            unsigned char *p=cache?buf+off:buf;
            if(pread(fd,p,n,KY_PAYLOAD_OFFSET+off)!=(ssize_t)n){
                EVP_MD_CTX_free(ctx);rc=E_DISK;goto done;
            }
            if((!k && !at && memcmp(p,"\xd0\x0d\xfe\xed",4)) ||
               (k && (memcmp(p,"UBI#",4)||memcmp(p+KY_PAGE,"UBI!",4))) ||
               EVP_DigestUpdate(ctx,p,n)!=1){
                EVP_MD_CTX_free(ctx);goto done;
            }
            crc=crc32(crc,p,n);
            if(progress){
                unsigned pct=(off+n)*100ULL/total;
                if(pct)progress(pct);
            }
        }
        int valid=EVP_DigestFinal_ex(ctx,hash,NULL)==1 && !memcmp(hash,img->sha,32);
        EVP_MD_CTX_free(ctx);
        if(!valid)goto done;
    }
    if(crc!=expected)goto done;
    if(cache){*cache=buf;buf=NULL;}
    rc=OK;
done:
    free(buf);
    return rc;
}
