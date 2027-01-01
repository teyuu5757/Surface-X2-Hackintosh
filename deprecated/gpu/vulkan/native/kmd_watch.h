// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// rc24. What a submission reads, noted when it is given and compared when it
// ends. Since rc22 a client goes on while the GPU works: what it changes or
// gives back too early the GPU reads wrongly, or not at all, and on the
// Surface that is a hang without a page fault. A stand-in without a GPU can
// still say so exactly. Followed are the commands: buffers they call, groups
// of draw state, state loaded from memory, shaders, vertex buffers, and the
// first descriptor of each set with the image it names, and the targets. Registers and packets
// as Mesa's a6xx.xml and adreno_pm4.xml describe them (MIT).
#pragma once
#include <cstdint>
#include <map>
#include <set>
#include <vector>

namespace m7 {
struct Watch {
    enum Kind : unsigned { Commands, State, Loaded, Shader, Vertices, Descriptors, Image, Kinds };
    static const char *name(unsigned k) {
        static const char *names[]={"commands","draw state","loaded state","shader","vertices","descriptors","image"};
        return names[k];
    }
    // PAGE: where its first word lies, so that other memory at the same address is noticed too.
    struct Item {uint64_t va;unsigned words,hash;Kind kind;const unsigned *page;};
    struct Note {
        std::vector<Item> items;
        std::set<std::pair<uint64_t,unsigned>> seen;
    };
    // The word of the client's memory at an address, or nullptr where nothing is mapped.
    const unsigned *(*word)(void *,uint64_t)=nullptr;
    void *who=nullptr;
    unsigned long long watched[Kinds]{},changed[Kinds]{},gone[Kinds]{};
    unsigned odd=0;     // a packet that could not be followed

    // One page at a time: the pages of a buffer lie anywhere.
    bool hash(uint64_t va,unsigned words,unsigned &h) const {
        h=2166136261u;
        const unsigned *at=nullptr;
        for (unsigned i=0;i<words;i++) {
            const uint64_t a=va+4ull*i;
            if (!i || !(a&4095)) {
                at=word(who,a);
                if (!at) return false;
            }
            h=(h^*at++)*16777619u;
        }
        return true;
    }
    void add(Note &n,Kind kind,uint64_t va,unsigned words) {
        va&=~3ull;
        if (!va || !words || !n.seen.insert({va,words}).second) return;
        Item item{va,words,0,kind,word(who,va)};
        // What is not there when it is given is not the client's to keep (an unused register).
        if (!hash(va,words,item.hash)) return;
        n.items.push_back(item);
        ++watched[kind];
    }
    // An image or a target: that it stays where it is. What is in it is the GPU's.
    void place(Note &n,uint64_t va) {
        va&=~63ull;
        const unsigned *at=va ? word(who,va):nullptr;
        if (!at || !n.seen.insert({va,0}).second) return;
        n.items.push_back({va,0,0,Image,at});
        ++watched[Image];
    }
    void follow(Note &n,uint64_t va,unsigned words,Kind kind,unsigned depth=0) {
        if (!va || !words || depth>8 || n.seen.count({va,words})) return;
        add(n,kind,va,words);
        std::vector<unsigned> w(words);
        for (unsigned i=0;i<words;i++) {
            const unsigned *at=word(who,va+4ull*i);
            if (!at) {++odd;return;}
            w[i]=*at;
        }
        std::map<unsigned,unsigned> regs;
        for (unsigned i=0;i<words;) {
            const unsigned head=w[i],kindOf=head>>28,count=kindOf==7 ? head&0x7fff:head&0x7f;
            if ((kindOf!=7 && kindOf!=4) || i+1+count>words) {++odd;return;}
            const unsigned *p=w.data()+i+1;
            if (kindOf==4) for (unsigned k=0;k<count;k++) regs[(head>>8&0x7ffff)+k]=p[k];
            else switch (head>>16&0x7f) {
            case 0x3f:
                if (count>=3) follow(n,p[0]|uint64_t(p[1])<<32,p[2]&0xfffff,Commands,depth+1);
                break;
            case 0x50:
                if (count>=4 && p[3]) follow(n,p[1]|uint64_t(p[2])<<32,p[3],Commands,depth+1);
                break;
            case 0x43:
                for (unsigned g=0;g+2<count;g+=3)
                    if ((p[g]&0xffff) && !(p[g]&0x60000)) follow(n,p[g+1]|uint64_t(p[g+2])<<32,p[g]&0xffff,State,depth+1);
                break;
            case 0x5c:  // CP_CONTEXT_REG_BUNCH
                for (unsigned k=0;k+1<count;k+=2) regs[p[k]]=p[k+1];
                break;
            case 0x32: case 0x34: case 0x36: {
                if (count<3 || (p[0]>>16&3)!=2) break;
                const unsigned type=p[0]>>14&3,block=p[0]>>18&15,units=p[0]>>22;
                if (block>=8 && type==0) break;                 // shaders are noted by their registers
                const unsigned each=type==1 ? (block<8 ? 16:4):type==2 ? 2:type==0 ? 4:16;
                add(n,Loaded,p[1]|uint64_t(p[2])<<32,units*each);
                break;
            }
            }
            i+=1+count;
        }
        const auto wide=[&](unsigned r) {return regs.count(r) ? regs[r]|(regs.count(r+1) ? uint64_t(regs[r+1])<<32:0):0ull;};
        // Base, and the size in units of 128 bytes.
        static constexpr unsigned shaders[][2]={{0xa81c,0xa824},{0xa983,0xab05},{0xa9b4,0xa9bc}};
        for (const auto &s:shaders) if (regs.count(s[0]) && regs.count(s[1])) add(n,Shader,wide(s[0]),(regs[s[1]]&0xffff)*32);
        for (unsigned v=0;v<32;v++) if (regs.count(0xa010+4*v) && regs.count(0xa012+4*v))
            add(n,Vertices,wide(0xa010+4*v),regs[0xa012+4*v]/4);
        for (const unsigned base:{0xa9e8u,0xab0au}) for (unsigned d=0;d<8;d++) {
            const uint64_t set=wide(base+2*d)&~63ull;
            if (!set || !word(who,set)) continue;
            add(n,Descriptors,set,16);
            const unsigned *t=word(who,set);
            place(n,t[0]|uint64_t(t[1]&0x1ffff)<<32);
        }
        // Colour and depth targets, and both ends of a resolve and of a copy.
        for (unsigned i=0;i<8;i++) place(n,wide(0x8825+8*i));
        for (const unsigned r:{0x8875u,0x88d8u,0x8c18u,0xb2c2u}) place(n,wide(r));
    }
    // SAY(kind, address, words, gone) for each that is not as it was.
    template<class F> void compare(const Note &n,F say) {
        for (const auto &i:n.items) {
            unsigned now=0;
            const bool there=word(who,i.va)==i.page && (!i.words || hash(i.va,i.words,now));
            if (there && (!i.words || now==i.hash)) continue;
            ++(there ? changed:gone)[i.kind];
            say(i,!there);
        }
    }
};
}
