#include "../kernel/em4100.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Independent encoder: write the ten data rows with row and column parity. */
static uint64_t frame_for(const uint8_t id[5])
{
    uint64_t bits=0x1ff;
    unsigned columns=0;
    for(unsigned i=0;i<10;i++) {
        unsigned nibble=(id[i/2]>>(i%2?0:4))&15;
        columns^=nibble;
        bits=(bits<<5)|(nibble<<1)|__builtin_parity(nibble);
    }
    return (bits<<5)|(columns<<1);
}

static void clean_start(const uint8_t id[5], unsigned half, unsigned polarity, unsigned start)
{
    uint64_t frame = frame_for(id);
    struct em_decoder decoder = {0};
    uint8_t out[5];
    unsigned last = 2, prev = 0;
    for (unsigned i = 0; i < 136; i++) {
        unsigned pos = (start + i) % 128;
        unsigned level = ((frame >> (63 - pos / 2)) & 1) ^ (pos & 1) ^ polarity;
        if (last == level)
            continue;
        unsigned now = i * half + (i * 17) % 31;
        if (last != 2 && em_edge(&decoder, now - prev, !level, out) == EM4100_CLEAN) {
            assert(now >= 126 * half && now < 50000);
            assert(!memcmp(id, out, sizeof(out)));
            return;
        }
        last = level;
        prev = now;
    }
    assert(0 && "clean signal did not decode within a frame");
}

static void test_jitter(void)
{
    struct em_rate r={0};
    uint8_t out[5];
    /* Adjacent intervals from one of the J17 captures. */
    const unsigned gaps[] = {256, 288, 194, 350, 224};
    for(unsigned i=0;i<sizeof(gaps)/sizeof(*gaps);i++)
        assert(!em_direct(&r,gaps[i],i&1,256,out));
    assert(r.precise==4);
    /* A gap near 1.5 half-bits must invalidate the single-frame path. */
    assert(!em_direct(&r,380,1,256,out));
    assert(r.precise==0);
}

static void replay(unsigned shift,unsigned polarity,int discard_edges)
{
    const uint8_t id[]={0x12,0x34,0x56,0x78,0x90};
    uint64_t frame=frame_for(id);
    struct em_window w={0};
    struct em_decoder d={0};
    uint32_t now=UINT32_MAX-8000, previous_edge=now, random=9;
    unsigned last=0,direct=0,folded=0;
    for(unsigned i=0;i<128*125;i++,now+=1U<<shift) {
        unsigned bit=(frame>>(63-(i/2)%64))&1;
        unsigned level=bit^(i%2==0)^polarity;
        uint8_t out[5];
        if(level==last)continue;
        last=level;
        random=random*1664525U+1013904223U;
        if(discard_edges && (random>>30)==0)continue;
        uint32_t observed=now+((random>>23)&31);
        if(em_edge(&d,observed-previous_edge,!level,out)) {
            assert(!memcmp(out,id,5));direct++;
        }
        if(em_observe(&w,observed,!level,shift,out)) {
            assert(!memcmp(out,id,5));folded++;
            if(!discard_edges && folded == 2) assert(i < 8 * 128);
        }
        previous_edge=observed;
    }
    if(!discard_edges)assert(direct>=2);
    assert(folded>=2);
}

int main(void)
{
    const uint8_t id[]={1,2,3,4,5};
    uint8_t result[5];
    uint64_t valid=frame_for(id);
    assert(em_unpack(valid,result)&&!memcmp(id,result,5));
    for(unsigned bit=0;bit<64;bit++)
        assert(!em_unpack(valid^(1ULL<<bit),result));
    /* One flipped bit in this frame forms another valid code when rotated
     * and inverted. Such ambiguous frames must wait for confirmation. */
    const uint8_t ambiguous[] = {0x21, 0x87, 0x33, 0x60, 0x07};
    assert(!em_unique_frame(frame_for(ambiguous) ^ (1ULL << 30), result));
    const uint8_t tags[][5] = {
        {0x12,0x34,0x56,0x78,0x90}, {0x15,0x00,0x38,0x4e,0xa9}, {0x53,0x00,0x9d,0xa2,0xe1}
    };
    test_jitter();
    for(unsigned shift=7;shift<=8;shift++)
        for(unsigned invert=0;invert<=1;invert++) {
            for(unsigned tag=0;tag<sizeof(tags)/sizeof(*tags);tag++)
                for(unsigned start=0;start<128;start++)
                    clean_start(tags[tag],1U<<shift,invert,start);
            replay(shift,invert,0);
            replay(shift,invert,1);
        }
    struct em_window sparse={0};
    for(unsigned i=0;i<12000;i++)
        assert(!em_observe(&sparse,i*512,i&1,8,result));
    puts("PASS EM4100 parity, frame boundaries, RF/32 and RF/64, polarity, jitter, missing edges and timer wrap");
}
