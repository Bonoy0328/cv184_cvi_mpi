"""Linux host check of actual SIP UAC, delivery, codecs and FU-A, no devices."""
import audioop
import ctypes as C
import re
import os
import select
from pathlib import Path
import socket
import struct
import subprocess
import tempfile
import time
from sip_desk import message, reply, Avc, udp

STUB = """
#include "call_media.h"
#include "intercom.h"
#include "sip_config.h"
#include <string.h>
#include <arpa/inet.h>
#include <unistd.h>
/* Keep host tests on loopback even when sip_desk is listening on the
 * physical Ethernet IP at port 5060. The production port numbers stay. */
int __real_bind(int,const struct sockaddr *,socklen_t);
int __wrap_bind(int fd,const struct sockaddr *addr,socklen_t size) {
    if(addr->sa_family!=AF_INET||size!=sizeof(struct sockaddr_in))return -1;
    struct sockaddr_in local=*(const struct sockaddr_in *)addr;
    local.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    return __real_bind(fd,(const struct sockaddr *)&local,sizeof(local));
}
void *call_sound(void *v) {
    struct call_media *m=v;
    unsigned char data[160]={0};
    rtp_send(&m->audio,1,data,sizeof(data));
    while(!atomic_load(&m->stop))usleep(5000);
    return NULL;
}
void *call_video(void *v) {
    struct call_media *m=v;
    unsigned char nal[3000]={0,0,0,1,0x67,42,0,0,1,0x65,[10 ... 2999]=0xab};
    rtp_h264(&m->video,nal,sizeof(nal));
    return NULL;
}
int current(void){return call_status().state;}
int level(void){return call_status().level;}
int muted(void){return call_status().muted;}
int factory_defaults(const char *dir) {
    struct sip_config c;
    return !sip_config_load(dir,&c) && !strcmp(c.ip,"192.168.31.57") &&
           !strcmp(c.port,"5060") && !strcmp(c.extension,"1001") && c.enabled && c.volume==4;
}
"""
IP='127.0.0.1'
with tempfile.TemporaryDirectory() as directory:
    lib=directory+'/check.so'
    subprocess.run(['gcc','-O2','-Wall','-Wextra','-Werror','-shared','-fPIC','-I.',
                    'intercom.c','sip_config.c','call_media.c','-x','c','-','-pthread','-Wl,--wrap=bind','-o',lib],
                   input=STUB,text=True,check=True)
    client=C.CDLL(lib)
client.g711_decode.restype=C.c_int16
client.g711_encode.restype=C.c_uint8
for pt, decode in [(0,audioop.ulaw2lin),(8,audioop.alaw2lin)]:
    encode=audioop.lin2alaw if pt else audioop.lin2ulaw
    pcm=range(-32768,32768)
    assert bytes(client.g711_encode(x,pt) for x in pcm)==encode(struct.pack('<65536h',*pcm),2)
    for k in range(256):
        x=struct.unpack('<h',decode(bytes([k]),2))[0]
        assert client.g711_decode(k,pt)==x
        assert client.g711_decode(client.g711_encode(x,pt),pt)==x
client.rtp_voice.argtypes=[C.c_char_p,C.c_size_t,C.c_int,C.c_void_p,C.c_void_p]
ts=C.c_uint32()
out=C.c_void_p()
header=bytes.fromhex('b188 1234 12345678 abcd4321 00000000 fefe 0001 00000000')
payload=header+b'X'*160+b'\0\x02'
assert client.rtp_voice(payload,len(payload),8,C.byref(ts),C.byref(out))==160
assert ts.value==0x12345678
for bad in (payload[:16],payload[:-1]+b'\xff',header):
    assert client.rtp_voice(bad,len(bad),8,C.byref(ts),C.byref(out))<0

def get(method):
    p,src=sig.recvfrom(4096)
    m,h,b=message(p)
    assert m==method,(method,m)
    return src,h,b

def ring():
    client.call_start(config,1)
    dst,h,body=get('INVITE')
    assert 'm=video 24002 RTP/AVP 96' in body
    reply(sig,dst,h,'180 Ringing','desk')
    return dst,h

with tempfile.TemporaryDirectory() as cfg, udp(IP,0) as sig, udp(IP,0) as a, udp(IP,0) as v:
    config=os.fsencode(cfg)
    path=Path(cfg)/'sip-peer'
    os.environ.pop('KY50_SIP_PEER',None)
    assert client.factory_defaults(config)
    for s in [sig,a,v]:
        s.settimeout(2)
    os.environ['KY50_SIP_PEER']='broken'
    client.call_start(config,1)
    assert client.current()==12
    os.environ['KY50_SIP_PEER']='1001@127.0.0.1:'+str(sig.getsockname()[1])
    addr='0009@127.0.0.1:'+str(sig.getsockname()[1])
    for bad in ['',addr+'\rbroken',addr+'\nenabled=1 volume=0',addr+'\nenabled=0 volume=9',
                addr+'\nunknown',addr+'\0','123@0.0.0.0:5060','1@224.0.0.1:5060','x@127.0.0.1:60']:
        path.write_text(bad)
        client.call_start(config,1)
        assert client.current()==12,bad
    path.write_text(addr+'\nenabled=0 volume=8\n')
    client.call_start(config,1)
    assert client.current()==14 and client.level()==8
    assert not select.select([sig],[],[],.1)[0]
    for extra,level in [('\nenabled=1 volume=7\n',7),('\r\n',4)]:
        path.write_text(addr+extra)
        dst,h=ring()
        assert client.level()==level and 'sip:'+addr in h['to']
        reply(sig,dst,h,'486 Busy Here','desk')
        get('ACK')
        client.call_close()
    path.unlink()
    print('PASS SIP defaults, disabled and invalid no-call, saved extension, remote port, volume, legacy and override')
    dst,h=ring()
    reply(sig,dst,h,'486 Busy Here','desk')
    get('ACK')
    client.call_close()
    assert client.current()==7
    dst,h=ring()
    time.sleep(.1)
    client.call_stop()
    _,cancel,_=get('CANCEL')
    reply(sig,dst,cancel,'200 OK','desk')
    reply(sig,dst,h,'487 Request Terminated','desk')
    get('ACK')
    client.call_close()
    for video in [True,False]:
        dst,h=ring()
        audio=a.getsockname()[1]
        port=v.getsockname()[1] if video else 0
        body=(f'v=0\r\nc=IN IP4 {IP}\r\nm=audio {audio} RTP/AVP 8\r\na=sendrecv\r\n'
              f'm=video {port} RTP/AVP 96\r\na=rtpmap:96 H264/90000\r\n'
              'a=fmtp:96 packetization-mode=1\r\na=recvonly\r\n')
        reply(sig,dst,h,'200 OK','desk',body)
        get('ACK')
        assert len(a.recv(2048))==172
        if video:
            decoder=Avc()
            frames=[decoder.push(v.recv(1500)) for _ in range(4)]
            assert frames==[None,None,None,b'\0\0\0\1g*\0\0\0\1e'+bytes([171])*2990]
        reply(sig,dst,h,'200 OK','desk',body)
        get('ACK')
        assert client.current()==(3 if video else 4)
        assert client.level()==4 and not client.muted()
        client.call_control(1,0)
        assert client.muted()
        for _ in range(10):
            client.call_control(0,1)
        assert client.level()==8
        for _ in range(10):
            client.call_control(0,-1)
        assert client.level()==1
        client.call_control(1,0)
        assert not client.muted()
        if video:
            client.call_stop()
            _,bye,_=get('BYE')
            reply(sig,dst,bye,'200 OK','desk')
        else:
            def hang(tag):
                sig.sendto(('BYE sip:ky50@127.0.0.1 SIP/2.0\r\nVia: SIP/2.0/UDP 127.0.0.1;branch=z9hG4bKbye\r\n'
                            f'From: {h["to"]};tag={tag}\r\nTo: {h["from"]}\r\nCall-ID: {h["call-id"]}\r\n'
                            'CSeq: 2 BYE\r\nContent-Length: 0\r\n\r\n').encode(),dst)
            hang('bad')
            time.sleep(.1)
            assert client.current()==4
            hang('desk')
            get('SIP/2.0')
        client.call_close()
        assert client.current()==6
    dst,h=ring()
    reply(sig,dst,h,'200 OK','desk',body.replace(IP,'192.0.2.1'))
    get('ACK')
    _,bye,_=get('BYE')
    reply(sig,dst,bye,'200 OK','desk')
    client.call_close()
    assert client.current()==11
print('PASS SIP dialog, cancel, busy, duplicate 200, disconnect, SDP peer pin, voice only, G711, H264 FU-A')
