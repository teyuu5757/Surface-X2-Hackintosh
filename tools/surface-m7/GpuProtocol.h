// SPDX-License-Identifier: BSD-2-Clause-Patent
// Surface Mahua. Wire formats based on the X1EAdrenoGmu/Cp helpers and the
// Qualcomm Gen8 interface references in docs/en/surface-m7.md.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>

namespace m7 {
constexpr unsigned page = 4096, code = 0x4000, codeEnd = 0x400000;
constexpr unsigned dummy = 0x60000000, debug = 0x60400000, logBase = 0x60800000, hfi = 0x60804000;
constexpr unsigned sqeBase = 0x10000000, aqeBase = sqeBase + 0x20000, ring = sqeBase + 0x30000;
constexpr unsigned shadow = ring + 0x8000, list = shadow + page, pixels = list + page, fence = pixels + page;
constexpr unsigned color = 0xff178ad3, finish = 0x72584631, side = 16, count = side * side;
constexpr unsigned signature = 0x77397378;

struct Images {
    const unsigned *fw, *sq, *aq;
    unsigned fwSize, sqSize, aqSize;
    // The hash-pinned release contains twelve allocation records followed by
    // four payloads. Check *all* targets before the first write to TCM.
    bool valid() const {
        if (!fw || !sq || !aq || fwSize != 117596 || sqSize != 119828 || aqSize != 31940 ||
            sq[0] || aq[0] || sq[1] != 0x1700100 || aq[1] != 0x1700030) return false;
        constexpr unsigned addr[] = {0,0x4000,0x10007f98,0x10007fdc};
        constexpr unsigned len[] = {0x210,0x1c80c,0x28,0x18};
        for (unsigned i=0;i<48;i+=4) if (fw[i+1] || fw[i+2] != (i<36 ? 1u : 7u)) return false;
        unsigned at=48;
        for (unsigned i=0;i<4;i++) {
            if (at+4 > fwSize/4 || fw[at]!=addr[i] || fw[at+1]!=len[i] ||
                fw[at+2]!=0xefbeadde || fw[at+3]!=0xefbeadde) return false;
            at += 4 + len[i]/4;
        }
        return at == fwSize/4;
    }
    template<class Writer> bool load(Writer write) const {
        if (!valid()) return false;
        for (unsigned i=48;i<fwSize/4;i+=4+fw[i+1]/4)
            if (!write(fw[i],fw+i+4,fw[i+1])) return false;
        return true;
    }
};

struct Votes {
    // HFI v2 TABLE: version, table type, GX rows, GMU rows. Limit the
    // experiment to the lowest supported state plus the mandatory off row.
    unsigned perf[17]{}, bw[160]{}, found=0, phase=0;
    struct Entry {
        const uint8_t *data = nullptr;
        unsigned size = 0, addr = 0;
        static unsigned u16(const uint8_t *p) { return p[0] | (p[1]<<8); }
        static unsigned u32(const uint8_t *p) { return u16(p) | (u16(p+2)<<16); }
        bool level(unsigned request,unsigned &idx,unsigned &actual) const {
            if (!data || size < 4 || size > 128 || (size & 1) || u16(data)) return false;
            for (idx=1;idx<size/2;idx++) {
                actual=u16(data+idx*2);
                if (!actual || actual < u16(data+idx*2-2)) return false;
                if (actual>=request) return actual<=128;
            }
            return false;
        }
    };
    bool make(const uint8_t *db,unsigned n) {
        phase=1;
        if (!db || n!=0x20000 || Entry::u32(db+4)!=0x0c0330db) return false;
        phase=2;
        static const char keys[][9]={"gfx.lvl","cx.lvl","mx.lvl","gmxc.lvl","gbx.lvl","SH0","MC0","ACV","CN0"};
        Entry e[9]{};
        for (unsigned i=0;i<8;i++) {
            const auto *r=db+8+i*16;
            if (!Entry::u16(r)) break;
            unsigned head=144+Entry::u16(r+2), aux=144+Entry::u16(r+4), entries=Entry::u16(r+6);
            if (entries>(n-head)/24) return false;
            for (unsigned j=0;j<entries;j++) {
                const auto *d=db+head+24*j;
                for (unsigned k=0;k<9;k++) if (!memcmp(d,keys[k],8)) {
                    unsigned pos=aux+Entry::u16(d+22), len=Entry::u16(d+20);
                    if (e[k].data || pos>n || len>n-pos) return false;
                    e[k]={db+pos,len,Entry::u32(d+16)};
                    found |= 1u<<k;
                }
            }
        }
        perf[2]=1; perf[3]=2; perf[4]=3; perf[6]=~0u;
        perf[11]=2; perf[12]=2;
        unsigned gx,gv,cx,cv,mx,gm,other;
        phase=3;
        if (!e[0].level(56,gx,gv) || !e[1].level(64,cx,cv) ||
            !e[2].level(cv,mx,other) || !e[e[3].data?3:2].level(gv,gm,other)) return false;
        perf[8]=(gv<<16)|(gm<<8)|gx;
        unsigned dep;
        if (!e[2].level(56,dep,other)) return false;
        perf[9]=0x0fffc0ffu|(dep<<8);
        if (e[4].data) {
            unsigned bx;
            if (!e[4].level(gv,bx,other)) return false;
            perf[9]=(perf[9]&~(63u<<20))|(bx<<20);
        }
        perf[10]=310000; perf[15]=(cv<<16)|(mx<<8)|cx; perf[16]=575000;
        constexpr unsigned commit=1u<<30, valid=1u<<29;
        phase=4;
        bw[1]=2; bw[2]=1; bw[3]=3; bw[4]=1;
        for (unsigned k=5;k<9;k++)
            if (!e[k].addr || (e[k].addr&3) || e[k].size<7) return false;
        bw[6]=e[8].addr; bw[12]=commit; bw[18]=commit|valid|1;
        for (unsigned j=0;j<3;j++) {
            auto &b=e[5+j];
            bw[24+j]=b.addr;
            unsigned flag=0;
            if (j==2 || b.data[6]!=e[6+j].data[6]) {flag=commit; bw[5]|=1u<<j;}
            bw[32+j]=flag;
            unsigned v=0;
            if (j<2) {
                unsigned unit=Entry::u32(b.data), width=Entry::u16(b.data+4);
                if (!width || !unit) return false;
                auto peak=(2136719ull*width/(j ? 4:16))*1000/unit;
                v=peak>0x3fff ? 0x3fff : (peak ? unsigned(peak) : 1);
            }
            bw[40+j]=flag|valid|v|(v<<14);
        }
        phase=5;
        return true;
    }
};

struct Queue {
    // Response header, echoed command, status and up to 16 payload words.
    static constexpr unsigned maxReply=19;
    unsigned reply[maxReply]{}, captured=0;
    unsigned seq=0, error=0, ack=0, reason=0, echo=0, publish=0;
    void init(unsigned *base) {
        memset(base,0,4*page);
        base[1]=168; base[2]=6; base[3]=12; base[4]=base[5]=3;
        for (unsigned i=0;i<3;i++) {
            auto *q=base+6+i*12;
            q[0]=1; q[1]=hfi+page*(i+1); q[2]=0xa00|i; q[3]=1024;
            q[6]=q[7]=q[8]=1;
        }
    }
    // Cold boot only. A single in-flight request and less than one ring of
    // traffic. Reject inconsistent producer indices instead of wrapping.
    unsigned send(unsigned *base,unsigned id,const unsigned *data,unsigned n) {
        ack=error=echo=reason=publish=captured=0;
        unsigned *q=base+6, at=q[11], end=at+((n+3)&~3u);
        if (!id || id>255 || !n || n>255 || at>=1024 || (at&3) || end>=1024 ||
            q[10]!=at || q[5] || seq>=4094 || q[1]!=hfi+page || q[3]!=1024 ||
            base[19]!=hfi+2*page || base[21]!=1024) {reason=1;return 0;}
        unsigned header=(++seq<<20)|(n<<8)|id;
        auto *dst=base+1024+at;
        dst[0]=header;
        for (unsigned j=1;j<end-at;j++) dst[j]=j<n ? data[j] : 0xfafafafa;
        // The caller publishes this index only after the payload reaches PoC.
        publish=end;
        return header;
    }
    int response(unsigned *base,unsigned request,unsigned at,unsigned end) {
        unsigned *q=base+18;
        if (end>=1024 || at>end || (at&3) || (end&3) || q[5] ||
            q[1]!=hfi+2*page || q[3]!=1024) {reason=2;return -1;}
        if (at==end) return 0;
        // Snapshot only published words, including an invalid header. Firmware
        // owns this page. Validate and journal the same copy before reuse.
        const volatile unsigned *src=base+2048+at;
        reply[0]=ack=src[0];
        unsigned words=(ack>>8)&255;
        captured=1;
        while (captured<words && captured<maxReply && captured<end-at) {
            reply[captured]=src[captured];
            ++captured;
        }
        if (words<2 || words!=captured) {reason=3;return -1;}
        unsigned id=ack&255;
        if (id==100) {reason=4;error=reply[1];return -1;}
        if (words<3) {reason=3;return -1;}
        echo=reply[1]; error=reply[2];
        // Gen8 echoed 0x0f in the outer ACK on the r3 Surface. Older GMUs
        // use the common ID 0x7e. The sequence belongs to the inner header.
        if (((ack>>16)&15)!=1 || (id!=0x7e && id!=(request&255))) {reason=5;return -1;}
        if (!request || (echo&0xfff000ff)!=(request&0xfff000ff)) {reason=6;return -1;}
        if (error) {reason=7;return -1;}
        q[10]=at+((words+3)&~3u);
        return 1;
    }
};

inline unsigned odd(unsigned v) {
    v^=v>>16; v^=v>>8; v^=v>>4;
    return (0x9669u>>(v&15))&1;
}
inline unsigned packet(unsigned op,unsigned words) {
    return 0x70000000u|(odd(op)<<23)|(op<<16)|(odd(words)<<15)|words;
}
inline unsigned initPackets(unsigned *r) {
    r[0]=packet(0x17,1); r[1]=1u<<27;
    r[2]=packet(0x48,7); r[3]=0x14b; r[4]=3; r[5]=0x20000000;
    r[6]=2; r[7]=list; r[8]=0; r[9]=1u<<31;
    return 10;
}
inline unsigned testPackets(unsigned *r,unsigned token) {
    // No shaders or display surface. A single fixed-size CP color fill,
    // completion cookie on a separate page and two write drains.
    unsigned i=0;
    r[i++]=packet(0x10,1); r[i++]=signature;
    r[i++]=packet(0x3d,count+2); r[i++]=pixels; r[i++]=0;
    for (unsigned j=0;j<count;j++) r[i++]=color;
    r[i++]=packet(0x12,0);
    r[i++]=packet(0x3d,3); r[i++]=fence; r[i++]=0; r[i++]=token;
    r[i++]=packet(0x12,0);
    return i;
}
static_assert(shadow-ring==32768 && fence+page<=sqeBase+0x40000);
} // namespace m7
