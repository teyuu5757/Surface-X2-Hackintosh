// SPDX-License-Identifier: MIT
// Adapted from SnapMetal AdrenoCompilerInput.m and AdrenoPipeline.m.
// Copyright (c) 2026 The Snapintosh contributors. See ../LICENSE-Snapintosh.txt.
// The XCM overlay keeps its original library for CPU replay. Never interpret
// an Apple GPU slice as AIR or upload metallib contents to the Surface GPU.
#pragma once
#include <CommonCrypto/CommonDigest.h>
#include <cstdint>
#include <cstring>
namespace surface23::library {
using Byte=uint8_t;
struct Span {const Byte *p=nullptr; size_t n=0;};
enum Status { Thin, Fat, Wrapped, Missing, NoAIR, Invalid, NotFound, Stage, Ambiguous,
              Range, Digest, Bitcode };
static inline uint16_t le16(const Byte *p) {return p[0]|(uint16_t(p[1])<<8);}
static inline uint32_t le32(const Byte *p) {return le16(p)|(uint32_t(le16(p+2))<<16);}
static inline uint64_t le64(const Byte *p) {return le32(p)|(uint64_t(le32(p+4))<<32);}
static inline uint32_t be32(const Byte *p) {return __builtin_bswap32(le32(p));}
static inline uint64_t be64(const Byte *p) {return __builtin_bswap64(le64(p));}
static inline bool fits(uint64_t at,uint64_t n,uint64_t total) {
    return at<=total && n<=total-at;
}
// FAT headers are big-endian. Select exactly one air64-v13 slice, including
// for libraries containing precompiled GPU-specific siblings. An invalid fat
// directory must never fall through to the embedded-library search.
static inline Status select(Span file,Span &out) {
    out={};
    if (!file.p || !file.n) return Missing;
    if (file.n<88 || file.n>(512u<<20)) return Invalid;
    const Byte *p=file.p;
    const unsigned magic=be32(p);
    if (magic==0xcafebabe || magic==0xcafebabf) {
        unsigned count=be32(p+4), stride=magic==0xcafebabe ? 20:32;
        if (!count || count>128 || 8+stride*count>file.n) return Invalid;
        for (unsigned i=0;i<count;i++) {
            const Byte *e=p+8+stride*i;
            uint64_t at=stride==20 ? be32(e+8):be64(e+8);
            uint64_t n=stride==20 ? be32(e+12):be64(e+16);
            unsigned align=be32(e+(stride==20 ? 16:24));
            if (!n || at<8+stride*count || !fits(at,n,file.n) || align>31 ||
                (at&((1ull<<align)-1))) return Range;
            if (be32(e)!=0x01000017 || be32(e+4)!=13) continue;
            if (out.p) return Ambiguous;
            out={p+at,size_t(n)};
        }
        if (!out.p) return NoAIR;
        if (out.n<88 || memcmp(out.p,"MTLB",4) || le64(out.p+16)!=out.n) return Invalid;
        return Fat;
    }
    if (magic==0xbebafeca || magic==0xbfbafeca) return Invalid;
    if (!memcmp(p,"MTLB",4)) {
        if (le64(p+16)!=file.n) return Range;
        out=file;
        return Thin;
    }
    // The native X1E frontend also receives libraryDataContents wrapped
    // in a short transport header. Bound both search and declared length.
    for (size_t i=1;i<=4096 && i<=file.n-88;i++) {
        if (memcmp(p+i,"MTLB",4)) continue;
        uint64_t n=le64(p+i+16);
        if (n<88 || !fits(i,n,file.n)) return Range;
        if (out.p) return Ambiguous;
        out={p+i,size_t(n)};
        i+=n-1;
    }
    return out.p ? Wrapped:Invalid;
}
static inline Status extract(Span file,const char *name,unsigned stage,Span &out,Status &container) {
    out={};
    Span lib{};
    container=select(file,lib);
    if (container>Wrapped) return container;
    if (!name || !*name || stage>2) return Missing;
    const size_t key=strlen(name)+1;
    const Byte *p=lib.p;
    // The target system supplies MTLB 2.9 as well as compiler output 2.4.
    if (le16(p+6)!=2 || le16(p+8)<4 || le16(p+8)>9) return Invalid;
    uint64_t at[4],sz[4],last=88;
    for (unsigned i=0;i<4;i++) {
        at[i]=le64(p+24+16*i);sz[i]=le64(p+32+16*i);
        unsigned prefix=i ? 0:4; // count is outside the directory size
        if (at[i]<last || !fits(at[i],prefix,lib.n) ||
            !fits(at[i]+prefix,sz[i],lib.n)) return Range;
        last=at[i]+prefix+sz[i];
    }
    unsigned count=le32(p+at[0]);
    if (!count || count>16384 || sz[0]>(8u<<20)) return Invalid;
    uint64_t pos=at[0]+4, end=pos+sz[0];
    Span found{};
    const Byte *hash=nullptr;
    bool other=false;
    for (unsigned i=0;i<count;i++) {
        if (!fits(pos,8,end)) return Range;
        unsigned bytes=le32(p+pos);
        if (bytes<8 || !fits(pos,bytes,end)) return Range;
        uint64_t stop=pos+bytes,off=0,n=0;
        const Byte *digest=nullptr;
        bool match=false,ended=false;
        unsigned bits=0,type=~0u;
        pos+=4;
        while (fits(pos,4,stop)) {
            const Byte *tag=p+pos;pos+=4;
            if (!memcmp(tag,"ENDT",4)) {ended=true;break;}
            if (!fits(pos,2,stop)) return Range;
            unsigned len=le16(p+pos);pos+=2;
            if (!fits(pos,len,stop)) return Range;
            const Byte *v=p+pos;pos+=len;
            unsigned bit=0;
            if (!memcmp(tag,"NAME",4)) {
                if (len<2 || v[len-1] || memchr(v,0,len-1)) return Invalid;
                match=len==key && !memcmp(v,name,key);bit=1;
            } else if (!memcmp(tag,"TYPE",4)) {
                if (len!=1) return Invalid;
                type=v[0];bit=2;
            } else if (!memcmp(tag,"HASH",4)) {
                if (len!=32) return Invalid;
                digest=v;bit=4;
            } else if (!memcmp(tag,"OFFT",4)) {
                if (len!=24) return Invalid;
                off=le64(v+16);bit=8;
            } else if (!memcmp(tag,"MDSZ",4)) {
                if (len!=8) return Invalid;
                n=le64(v);bit=16;
            }
            if (bits&bit) return Ambiguous;
            bits|=bit;
        }
        if (!ended || pos!=stop || (bits&3)!=3) return Invalid;
        if (!match) continue;
        if (type!=stage) {other=true;continue;}
        if (found.p) return Ambiguous;
        if (bits!=31 || n<4 || n>512*1024 || !fits(off,n,sz[3])) return Range;
        found={p+at[3]+off,size_t(n)};
        hash=digest;
    }
    if (pos!=end) return Invalid;
    if (!found.p) return other ? Stage:NotFound;
    Byte actual[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256(found.p,CC_LONG(found.n),actual);
    if (memcmp(actual,hash,sizeof(actual))) return Digest;
    if (le32(found.p)==0x0b17c0de) {
        if (found.n<20 || le32(found.p+4)) return Bitcode;
        unsigned offset=le32(found.p+8),length=le32(found.p+12);
        if (offset<20 || length<4 || !fits(offset,length,found.n)) return Bitcode;
        found={found.p+offset,length};
    }
    if (le32(found.p)!=0xdec04342) return Bitcode;
    out=found;
    return container;
}
} // namespace surface23::library
