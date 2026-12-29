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
    // HFI v2 TABLE: version, table type, GX rows, GMU rows.
    // rc21. Up to rc20 the table had the lowest state and the mandatory off
    // row, and the GPU ran at 310 MHz whatever it was given to do. Linux
    // (a6xx_gmu.c, a6xx_hfi.c: a8xx_hfi_send_perf_table) sends a row for each
    // operating point of the device tree, with the memory bandwidth of each,
    // and votes for the highest when the GMU starts. These are the points of
    // glymur.dtsi that every speed bin has, up to the nominal corner: kHz,
    // RPMh level, peak kB/s.
    // 27.3-0.0.3: and the setting of the adaptive clock (ACD), the
    // qcom,opp-acd-level of each point since Linux b6ff8cec8aaa. It stretches the
    // clock while the voltage dips. The two lowest points have none.
    struct Point { unsigned khz, level, kbps, adaptive; };
    // 27.3-0.0.4: up to 1350 MHz, the last point that every speed bin has. The fuse
    // of this Surface reads 0 (27.3-0.0.3), a bin that Linux gives 1700 MHz too.
    static constexpr unsigned mostLevels=9;
    static constexpr Point points[mostLevels]={
        {310000,56,2136719,0},{410000,64,6074219,0},{572000,128,12449219,0xe02d5ffd},
        {760000,192,12449219,0xc0285ffd},{820000,224,16500000,0xa82e5ffd},{915000,256,16500000,0x882d5ffd},
        {1070000,320,16500000,0x882b5ffd},{1185000,384,16500000,0x882a5ffd},{1350000,416,18597657,0x882a5ffd}};
    static constexpr unsigned cxPoints=4, cxLevel[cxPoints]={64,128,192,256}, cxKhz[cxPoints]={575000,700000,725000,750000};
    // perf: the words of the message; levels: the rows after the off row
    // (those the command database has a corner for); bwOf: the row of the
    // bandwidth table that goes with a level; gx, dep: the votes of a level.
    unsigned perf[5+3*(mostLevels+1)+2+2*(cxPoints+1)]{}, perfWords=0, bw[160]{}, found=0, phase=0;
    unsigned levels=0, bwOf[mostLevels+1]{}, gx[mostLevels+1]{}, dep[mostLevels+1]{}, cx=0;
    // The row voted for when the GMU starts: 572 MHz, the SVS corner. Not the
    // highest, as Linux votes: Linux then scales by load and has the GPU as a
    // cooling device of thermal zones (hot at 90 C); this driver does neither
    // yet, and the GPU stays at this row also when idle. The table rests on
    // Qualcomm's reference design (glymur.dtsi, unchanged by mahua.dtsi for
    // this GPU, 0x44060000); nobody has published it running on a Surface
    // with this chip. So the first step is a small one.
    static constexpr unsigned startLevel=3;
    unsigned start() const { return levels<startLevel ? levels:startLevel; }
    // The message that carries the settings (a6xx_hfi.h: a6xx_hfi_acd_table, as
    // a6xx_gmu_acd_probe fills it): version, a bit for each row that has one,
    // counted with the off row, one word a row, how many, and these in order.
    static constexpr unsigned adaptiveWords=5+16*2;
    unsigned adaptive(unsigned (&w)[adaptiveWords]) const {
        memset(w,0,sizeof(w));
        w[1]=1; w[3]=1;
        for (unsigned i=1;i<=levels;i++) if (points[i-1].adaptive) {w[2]|=1u<<i; w[5+w[4]++]=points[i-1].adaptive;}
        return w[4];
    }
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
        // Linux a6xx_gmu_rpmh_arc_index: the first corner at or above the
        // request; where none is and the rail only follows another, the highest.
        bool corner(unsigned request,bool clamp,unsigned &idx,unsigned &actual) const {
            if (!data || size < 4 || size > 128 || (size & 1) || u16(data)) return false;
            unsigned last=0;
            for (idx=1;idx<size/2;idx++) {
                actual=u16(data+idx*2);
                if (!actual) break;
                if (actual < u16(data+idx*2-2)) return false;
                if (actual>=request) return true;
                last=idx;
            }
            if (!clamp || !last) return false;
            idx=last; actual=u16(data+idx*2);
            return true;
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
        perf[2]=1; perf[4]=3; perf[6]=~0u;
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
        this->cx=(cv<<16)|(mx<<8)|cx;
        // 27.3-0.0.23: the votes for CX at every rate of the GMU's own clock that Linux's table has (glymur.dtsi, gmu_opp_table), as
        // a6xx_gmu_rpmh_arc_votes_init makes them. Until then only the first. The clock itself stays at 575 MHz, here and in Linux.
        unsigned cxVote[cxPoints]{this->cx}, cxRows=1;
        for (;cxRows<cxPoints;cxRows++) {
            unsigned c,v,s,other;
            if (!e[1].corner(cxLevel[cxRows],false,c,v) || !e[2].corner(v,true,s,other)) break;
            cxVote[cxRows]=(v<<16)|(s<<8)|c;
        }
        this->gx[1]=perf[8]; this->dep[1]=perf[9]; levels=1;
        // The rows above the first, as a6xx_gmu_rpmh_arc_votes_init and
        // a6xx_gmu_rpmh_dep_votes_init make them. A level the command
        // database has no GX corner for ends the table.
        for (unsigned i=1;i<mostLevels;i++) {
            unsigned p,pv,s,m,b,other;
            if (!e[0].corner(points[i].level,false,p,pv) || !e[e[3].data?3:2].corner(pv,true,s,other) ||
                !e[2].corner(points[i].level,true,m,other)) break;
            unsigned d=0x0fffc0ffu|(m<<8);
            if (e[4].data) {
                if (!e[4].corner(pv,true,b,other)) break;
                d=(d&~(63u<<20))|(b<<20);
            }
            this->gx[i+1]=(pv<<16)|(s<<8)|p; this->dep[i+1]=d; levels=i+1;
        }
        perf[3]=levels+1;
        for (unsigned i=1;i<=levels;i++) {
            perf[5+3*i]=this->gx[i]; perf[6+3*i]=this->dep[i]; perf[7+3*i]=points[i-1].khz;
        }
        const unsigned gmu=5+3*(levels+1);
        perf[gmu]=cxRows+1; perf[gmu+1]=2; perf[gmu+2]=perf[gmu+3]=0;
        for (unsigned i=0;i<cxRows;i++) {perf[gmu+4+2*i]=cxVote[i]; perf[gmu+5+2*i]=cxKhz[i];}
        perfWords=gmu+4+2*cxRows;
        constexpr unsigned commit=1u<<30, valid=1u<<29;
        phase=4;
        // One row of the bandwidth table for each different bandwidth, rising.
        unsigned rows=0, kbps[mostLevels+1]{};
        for (unsigned i=1;i<=levels;i++) {
            if (points[i-1].kbps!=kbps[rows]) kbps[++rows]=points[i-1].kbps;
            bwOf[i]=rows;
        }
        bw[1]=rows+1; bw[2]=1; bw[3]=3; bw[4]=1;
        for (unsigned k=5;k<9;k++)
            if (!e[k].addr || (e[k].addr&3) || e[k].size<7) return false;
        bw[6]=e[8].addr; bw[12]=commit; bw[18]=commit|valid|1;
        for (unsigned j=0;j<3;j++) {
            auto &b=e[5+j];
            bw[24+j]=b.addr;
            unsigned flag=0;
            if (j==2 || b.data[6]!=e[6+j].data[6]) {flag=commit; bw[5]|=1u<<j;}
            bw[32+j]=flag;
            for (unsigned r=1;r<=rows;r++) {
                // a6xx_gmu_rpmh_bw_votes_init: both votes of a bus; ACV is
                // fixed, with its performance mode (bit 2) from 16500000 kB/s.
                unsigned v=j==2 && kbps[r]>=16500000 ? 4:0, x=0;
                if (j<2) {
                    unsigned unit=Entry::u32(b.data), width=Entry::u16(b.data+4);
                    if (!width || !unit) return false;
                    auto peak=(uint64_t(kbps[r])*width/(j ? 4:16))*1000/unit;
                    v=peak>0x3fff ? 0x3fff : (peak ? unsigned(peak) : 1);
                    x=v<<14;
                }
                bw[32+8*r+j]=flag|valid|v|x;
            }
        }
        phase=5;
        return true;
    }
};

struct Queue {
    // Response header, echoed command, status and up to 16 payload words.
    static constexpr unsigned maxReply=19;
    unsigned reply[maxReply]{}, captured=0;
    unsigned seq=0, error=0, ack=0, reason=0, echo=0, publish=0, after=0;
    void init(unsigned *base) {
        memset(base,0,4*page);
        base[1]=168; base[2]=6; base[3]=12; base[4]=base[5]=3;
        for (unsigned i=0;i<3;i++) {
            auto *q=base+6+i*12;
            q[0]=1; q[1]=hfi+page*(i+1); q[2]=0xa00|i; q[3]=1024;
            q[6]=q[7]=q[8]=1;
        }
    }
    // A single request at a time. Until rc21 less than one ring of traffic;
    // rc22 votes again and again, so the indices and the sequence go around
    // as Linux's a6xx_hfi_queue_write()/_read() let them: by the words of the
    // queue, and modulo 0xfff. A message may lie across the end.
    unsigned send(unsigned *base,unsigned id,const unsigned *data,unsigned n) {
        ack=error=echo=reason=publish=captured=0;
        unsigned *q=base+6, at=q[11], size=(n+3)&~3u;
        if (!id || id>255 || !n || n>255 || at>=1024 || (at&3) ||
            q[10]!=at || q[5] || q[1]!=hfi+page || q[3]!=1024 ||
            base[19]!=hfi+2*page || base[21]!=1024) {reason=1;return 0;}
        seq=seq>=0xffe ? 1:seq+1;
        unsigned header=(seq<<20)|(n<<8)|id;
        auto *dst=base+1024;
        dst[at]=header;
        for (unsigned j=1;j<size;j++) dst[(at+j)&1023]=j<n ? data[j] : 0xfafafafa;
        // The caller publishes this index only after the payload reaches PoC.
        publish=(at+size)&1023;
        return header;
    }
    int response(unsigned *base,unsigned request,unsigned at,unsigned end) {
        unsigned *q=base+18;
        if (end>=1024 || at>=1024 || (at&3) || (end&3) || q[5] ||
            q[1]!=hfi+2*page || q[3]!=1024) {reason=2;return -1;}
        if (at==end) return 0;
        // Snapshot only published words, including an invalid header. Firmware
        // owns this page. Validate and journal the same copy before reuse.
        const volatile unsigned *src=base+2048;
        const unsigned have=(end-at)&1023;
        reply[0]=ack=src[at];
        unsigned words=(ack>>8)&255;
        captured=1;
        while (captured<words && captured<maxReply && captured<have) {
            reply[captured]=src[(at+captured)&1023];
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
        after=(at+((words+3)&~3u))&1023;
        if (error) {reason=7;return -1;}
        q[10]=after;
        return 1;
    }
    // The firmware has answered the last request with an error, and only that:
    // the answer is taken out of the queue, and the next request can be sent.
    bool refused(unsigned *base) {
        if (reason!=7) return false;
        base[18+10]=after;
        return true;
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
