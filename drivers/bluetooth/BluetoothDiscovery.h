// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Standard HCI discovery and pairing, Bluetooth Core Vol 4, Part E, §§7.1, 7.3, 7.7, 7.8.
// Only touch masks/timing. No synthetic devices, keys, confirmations or pairing successes.
#pragma once
#include <stdint.h>
#include <stddef.h>
struct M6Discovery {
    unsigned inquiries=0, completed=0, classic=0, legacy=0, extended=0, connectable=0;
    unsigned replies=0, names=0, converted=0, bad=0, adjusted=0, masks=0, vendor=0;
    unsigned starts=0, links=0, prompts=0, responses=0, auth=0, bonded=0, secure=0;
    unsigned disconnected=0, failures=0, last=0, scanErr=0, reason=0;
    unsigned general=0, cancelled=0, mode=0, filters=0, active=0, policy=0;
    unsigned discoverable=0, namedLinks=0, hid=0, nameRequests=0, nameReplies=0;
    unsigned smpTx=0, smpRx=0, request=0, response=0, rejection=0, security=0;
    unsigned smpError=0, pin=0, compares=0, decline=0, cmdError=0;
    // 27.3-0.0.2, the search for classic devices: how long the host has it take
    // (1.28 s each), after how many answers it may end, the strongest answer
    // (-dBm, 0: none), what the controller answers to itself (1: it can be
    // found, 2: it can be called), and whether LE is announced to other devices.
    unsigned length=0, limit=0, strongest=0, reachable=0, leHost=0, leAnnounced=0;
    bool legacyHost=false, legacyMask=false;
    // Wi-Fi is on 2.4 GHz as well: scans stay as the host wants them, and how many did.
    bool quiet=false;
    unsigned spared=0;
    void heard(uint8_t rssi) {
        const int dbm=int8_t(rssi);
        const unsigned x=dbm<0 ? unsigned(-dbm):0;
        if (x && x<=127 && (!get(strongest) || x<get(strongest))) put(strongest,x);
    }
    static unsigned get(const unsigned &x) { return __atomic_load_n(&x,__ATOMIC_ACQUIRE); }
    static void add(unsigned &x,unsigned n=1) { __atomic_fetch_add(&x,n,__ATOMIC_RELAXED); }
    static void put(unsigned &x,unsigned n) { __atomic_store_n(&x,n,__ATOMIC_RELEASE); }
    static unsigned u16(const uint8_t *p) { return p[0]|(unsigned(p[1])<<8); }
    static void set16(uint8_t *p,unsigned n) { p[0]=uint8_t(n); p[1]=uint8_t(n>>8); }
    void reset() { legacyHost=false; legacyMask=false; }
    void outcome(unsigned event,unsigned status,unsigned &counter) {
        if (status) { add(failures); put(last,(event<<8)|status); }
        else add(counter);
    }
    // Keep private/background scans passive. Widen an active 1M scan's
    // listening window only, never change a host filter list or own-address mode.
    void timing(uint8_t *s) {
        if (*s!=1) return;
        if (quiet) { add(spared); return; }
        unsigned interval=u16(s+1), window=u16(s+3);
        if (window<4 || interval>0x4000 || window>interval || window*2>=interval) return;
        if (interval>160 && window<80) interval=160;
        set16(s+1,interval);
        set16(s+3,(interval+1)/2);
        add(adjusted);
    }
    // Called on a private copy of outgoing H4 command frames.
    void command(uint8_t *h,size_t n) {
        if (n<4 || h[0]!=1 || n!=size_t(h[3])+4) return;
        unsigned op=u16(h+1);
        auto *p=h+4;
        if (op==0x0c03) reset();
        if (op==0x0401 && n==9) {
            add(inquiries);
            if (u16(p)==0x8b33 && p[2]==0x9e) add(general);
            put(length,p[3]); put(limit,p[4]);
        }
        if (op==0x0402 && n==4) add(cancelled);
        if (op==0x0c45 && n==5) put(mode,p[0]);
        if (op==0x0c1a && n==5) put(reachable,p[0]);
        // Write LE Host Support (Core 7.3.79). macOS sets the second byte, which
        // since version 4.1 must be 0, and this controller refuses the whole
        // command for it (0x11, measured in every boot). It then does not tell
        // classic devices that this computer knows LE too.
        if (op==0x0c6d && n==6) { if (p[0]==1) p[1]=0; put(leHost,p[0]); }
        if (op==0x0c05 && n>=6 && p[0]==1 && p[1]) add(filters);
        if (op==0x0419 && n==14) add(nameRequests);
        if (op==0x042d || op==0x042f || op==0x040e) add(decline);
        if (op==0x0405 || op==0x0409 || op==0x200d || op==0x2043) add(starts);
        if (op==0x042b || op==0x042c || op==0x042d || op==0x042e || op==0x042f ||
            op==0x040d || op==0x040e || op==0x0411 || op==0x201a || op==0x201b) add(responses);
        if (op==0x0c01 && n==12 && (p[0]&0x1f)) {
            // Include all inquiry variants and name completion. Keep the
            // host's SSP choice. Only complete an already enabled SSP mask.
            p[0]|=0x43; p[4]|=2; p[5]|=0x40;
            // An authenticating classic host needs the link-key, PIN,
            // encryption-change and authentication-complete events too.
            if (p[6]&0x3f) { p[0]|=0xa4; p[2]|=0xe0; }
            if (p[6]&0x3f) { p[6]|=0x3f; p[7]|=0x0c; }
            add(masks);
        }
        if (op==0x2001 && n==12 && (p[0]&3)) {
            legacyMask=!(p[1]&0x10);
            p[0]|=0x13; // legacy connection, advertising and LTK request
            add(masks);
        }
        if (op==0x200b && n==11) {
            legacyHost=true; timing(p);
            if (p[0]==1) { add(active); put(policy,p[6]); }
        }
        if (op==0x2041 && n>=12 && (p[2]==1 || p[2]==5) &&
            n==(p[2]==1?12u:17u)) {
            legacyHost=false; timing(p+3);
            if (p[3]==1) { add(active); put(policy,p[1]); }
        }
    }
    // Only count complete, unfragmented SMP PDUs. Nothing from the body
    // except a one-byte Pairing Failed reason enters the journal.
    void acl(const uint8_t *p,size_t n,bool tx) {
        if (n<10 || p[0]!=2 || (p[2]&0x30)==0x10 || (p[2]&0xc0) ||
            u16(p+3)!=n-5 || u16(p+5)!=n-9 || u16(p+7)!=6) return;
        add(tx?smpTx:smpRx);
        if (p[9]==1 && n==16) add(request);
        if (p[9]==2 && n==16) add(response);
        if (p[9]==5 && n==11) { add(rejection); put(smpError,p[10]); }
        if (p[9]==11 && n==11) add(security);
    }
    static unsigned attributes(const uint8_t *p,unsigned n) {
        unsigned bits=0;
        while (n>=2 && *p && *p<n) {
            if ((p[1]==8 || p[1]==9) && *p>1) bits|=1;
            if (p[1]==1 && *p==2 && (p[2]&3)) bits|=2;
            if ((p[1]==2 || p[1]==3) && (*p&1)) {
                for (unsigned i=2;i<*p;i+=2) if (u16(p+i)==0x1812) bits|=4;
            }
            unsigned k=unsigned(*p)+1;
            n-=k; p+=k;
        }
        return bits;
    }
    // Core 7.7.65.13. A complete legacy PDU inside an extended event
    // can be re-encoded for a legacy-only host. Keep genuine extended,
    // anonymous, fragmented and directed-with-private-address traffic intact.
    static int legacyType(unsigned flags) {
        switch (flags) {
            case 0x13:return 0;
            case 0x15:return 1;
            case 0x12:return 2;
            case 0x10:return 3;
            case 0x1b:case 0x1a:return 4;
            default:return -1;
        }
    }
    // Return zero to pass the original H4 frame unchanged. A transformed
    // report retains its address type, address, RSSI and exact advertising data.
    unsigned reports(const uint8_t *h,size_t n,uint8_t (&out)[258]) {
        const bool ext=h[3]==13;
        const unsigned head=ext?24:9;
        unsigned pos=5,count=h[4],used=5,candidates=0,responsesSeen=0,withName=0;
        unsigned named=0,visible=0,keyboards=0;
        if (!count) { add(bad); return 0; }
        bool convert=ext && legacyMask && legacyHost;
        for (unsigned i=0;i<count;++i) {
            if (n-pos<head+(ext?0:1)) { add(bad); return 0; }
            const uint8_t *p=h+pos;
            unsigned len=p[head-1], total=head+len+(ext?0:1);
            if (n-pos<total || (!ext && (len>31 || p[0]>4))) { add(bad); return 0; }
            pos+=total;
            int type=ext?legacyType(u16(p)):int(p[0]);
            const bool canLink=ext ? (p[0]&1) && !(p[0]&8) : type==0 || type==1;
            if (canLink) ++candidates;
            if (ext ? p[0]&8 : type==4) ++responsesSeen;
            const unsigned data=(ext && (p[0]&0x60)) ? 0 : attributes(p+head,len);
            if (data&1) { ++withName; if (canLink) ++named; }
            if ((data&2) && canLink) ++visible;
            if (data&4) ++keyboards;
            if (!convert || type<0 || p[2]>3 || len>31 || used+10+len>sizeof(out)) {
                convert=false;
                continue;
            }
            out[used++]=uint8_t(type);
            for (unsigned j=2;j<=8;++j) out[used++]=p[j];
            out[used++]=uint8_t(len);
            for (unsigned j=0;j<len;++j) out[used++]=p[head+j];
            out[used++]=p[13];
        }
        if (pos!=n) { add(bad); return 0; }
        add(ext?extended:legacy,count);
        add(connectable,candidates); add(replies,responsesSeen); add(names,withName);
        add(discoverable,visible); add(namedLinks,named); add(hid,keyboards);
        if (!convert) return 0;
        out[0]=4; out[1]=0x3e; out[2]=uint8_t(used-3); out[3]=2; out[4]=uint8_t(count);
        add(converted,count);
        return used;
    }
    unsigned event(const uint8_t *h,size_t n,uint8_t (&out)[258]) {
        if (n<4 || h[0]!=4 || n!=size_t(h[2])+3) return 0;
        unsigned e=h[1],value=h[3];
        if ((e==14 || e==15) && n>=7) {
            unsigned op=u16(h+(e==14?4:5)), st=e==14?h[6]:value;
            if (op==0x0c6d) put(leAnnounced,!st && get(leHost)==1);
            if (st && (op>>10)==63) add(vendor);
            else if (st) put(cmdError,(op<<8)|st);
            if (st && (op==0x0401 || op==0x200b || op==0x200c || op==0x2041 || op==0x2042))
                put(scanErr,(op<<8)|st);
            if (st && (op==0x0405 || op==0x0409 || op==0x0411 || op==0x200d || op==0x2043))
                outcome(e,st,links);
        } else if (e==7 && n==258 && !value) {
            add(nameReplies);
        } else if (e==1) {
            add(completed);
            if (value) put(scanErr,(0x0401<<8)|value);
        } else if (e==2 || e==0x22 || e==0x2f) {
            if (value && ((e==0x2f && value==1 && n==258) ||
                (e!=0x2f && n==4+14*value))) {
                add(classic,value);
                if (e==0x2f) heard(h[17]);
                if (e==0x22) for (unsigned i=0;i<value;++i) heard(h[17+14*i]);
            }
            else add(bad);
        } else if (e==0x3e && n>=5) {
            if (value==2 || value==13) return reports(h,n,out);
            if ((value==1 && n==22) || (value==10 && n==34) || (value==0x29 && n==37)) outcome(e,h[4],links);
            if (value==5) add(prompts);
        } else if (e==3 && n==14) outcome(e,value,links);
        else if (e==5 && n==7) { add(disconnected); put(reason,h[6]); }
        else if (e==6 && n==6) outcome(e,value,auth);
        else if ((e==8 || e==0x59) && n>=7 && (value || h[6])) outcome(e,value,secure);
        else if (e==0x36 && n==10) outcome(e,value,bonded);
        else if (e==0x16 || e==0x17 || e==0x31 || e==0x33 || e==0x34 || e==0x3b) {
            add(prompts);
            if (e==0x16) add(pin);
            if (e==0x33) add(compares);
        }
        return 0;
    }
};
