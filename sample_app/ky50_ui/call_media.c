#include "call_media.h"
#include <arpa/inet.h>
#include <string.h>
#include <sys/socket.h>

/* G.711 static RTP payloads 8 (A-law) and 0 (mu-law). */
uint8_t g711_encode(int x,int pt)
{
    int sign=x<0?0:128;
    /* mu-law quantizes signed PCM to 14 bits before taking magnitude. */
    if(x<0)x=pt?-x-1:((-x+3)&~3);
    if(!pt)x+=132;
    if(x>32767)x=32767;
    unsigned e=0;
    while(x>=(256<<e))e++;
    unsigned mantissa=(x>>(e||!pt?e+3:4))&15;
    return (sign|(e<<4)|mantissa)^(pt?0x55:0x7f);
}

int16_t g711_decode(uint8_t a,int pt)
{
    a^=pt?0x55:0x7f;
    int e=(a>>4)&7, m=a&15;
    int x=pt?((m*16+8+(e?256:0))<<(e?e-1:0)):(((m*8+132)<<e)-132);
    return a&128?x:-x;
}

int rtp_send(struct rtp_session *r,int marker,const uint8_t *p,size_t n)
{
    uint8_t pkt[1212]={0x80,(uint8_t)(r->pt|(marker?0x80:0))};
    if(!n||n>sizeof(pkt)-12)return -1;
    uint16_t seq=htons(r->seq++);
    uint32_t ts=htonl(r->ts),id=htonl(r->ssrc);
    memcpy(pkt+2,&seq,2);memcpy(pkt+4,&ts,4);memcpy(pkt+8,&id,4);
    memcpy(pkt+12,p,n);
    if(send(r->fd,pkt,12+n,MSG_DONTWAIT|MSG_NOSIGNAL)!=(ssize_t)(12+n))return -1;
    r->packets++;r->bytes+=n;
    return 0;
}

/* Skip CSRCs, optional extension and padding before decoding speech. */
int rtp_voice(const uint8_t *p,size_t n,int pt,uint32_t *ts,const uint8_t **payload)
{
    if(n<12||(p[0]>>6)!=2||(p[1]&127)!=pt)return -1;
    size_t off=12+4*(p[0]&15);
    if(p[0]&16) {
        if(off+4>n)return -1;
        off+=4+4*((p[off+2]<<8)|p[off+3]);
    }
    if(p[0]&32) {
        unsigned pad=p[n-1];
        if(!pad||pad>n)return -1;
        n-=pad;
    }
    if(off>=n||n-off>480)return -1;
    uint32_t t;
    memcpy(&t,p+4,4);*ts=ntohl(t);*payload=p+off;
    return (int)(n-off);
}

/* Annex B to RFC 6184 single-NAL / FU-A. Only the last packet of the
 * access unit carries the marker. Parameter sets travel in-band. */
static size_t start_code(const uint8_t *p,size_t n,size_t pos)
{
    while(pos+2<n) {
        if(!p[pos]&&!p[pos+1]&&p[pos+2]==1)return pos;
        pos++;
    }
    return n;
}
int rtp_h264(struct rtp_session *r,const uint8_t *data,size_t n)
{
    size_t start=start_code(data,n,0);
    if(start==n)return -1;
    while(start<n) {
        size_t i=start+3;
        start=start_code(data,n,i);
        size_t end=start;
        while(end>i&&!data[end-1])end--;
        if(end<=i)continue;
        if(end-i<=1200) {
            if(rtp_send(r,start==n,data+i,end-i))return -1;
            continue;
        }
        uint8_t hdr=data[i++];
        uint8_t frag[1200]={(uint8_t)((hdr&0xe0)|28),(uint8_t)((hdr&31)|0x80)};
        while(i<end) {
            size_t len=end-i>1198?1198:end-i;
            if(i+len==end)frag[1]|=0x40;
            memcpy(frag+2,data+i,len);
            i+=len;
            if(rtp_send(r,start==n&&i==end,frag,len+2))return -1;
            frag[1]&=0x1f;
        }
    }
    return 0;
}
