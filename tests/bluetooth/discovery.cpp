// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
#include <cassert>
#include <vector>
#include <cstring>
#include "../../drivers/bluetooth/BluetoothDiscovery.h"
#include "../../drivers/bluetooth/X1EBtH4.h"

struct Stream {
    M6Discovery d{};
    x1e_bt_h4 h{};
    std::vector<uint8_t> wire,host;
    static int send(void *ctx,const uint8_t *p,size_t n) {
        Stream &s=*static_cast<Stream *>(ctx);
        s.wire.assign(p,p+n);
        s.d.command(s.wire.data(),n);
        return 0;
    }
    static int recv(void *ctx,const uint8_t *p,size_t n) {
        Stream &s=*static_cast<Stream *>(ctx);
        uint8_t out[258];
        unsigned len=s.d.event(p,n,out);
        if (len) s.host.assign(out,out+len);
        else s.host.assign(p,p+n);
        return 0;
    }
    Stream() {
        x1e_bt_h4_ops ops={this,send,recv,nullptr,nullptr,nullptr,nullptr};
        x1e_bt_h4_init(&h,&ops,true,true,false);
        x1e_bt_h4_set_coex_enabled(&h,false);
    }
    void tx(std::vector<uint8_t> bytes) {
        for (auto c:bytes) x1e_bt_h4_feed_tx(&h,&c,1);
    }
    void rx(std::vector<uint8_t> bytes) {
        for (auto c:bytes) x1e_bt_h4_feed_rx(&h,&c,1);
    }
};
int main() {
    Stream s;
    s.tx({1,1,12,8,1,0,0,0,0,0,1,0});
    assert((s.wire[4]&0x43)==0x43 && s.wire[10]==0x3f);
    s.tx({1,1,32,8,1,0,0,0,0,0,0,0});
    assert((s.wire[4]&0x13)==0x13);
    s.tx({1,11,32,7,1,0xe0,1,48,0,0,2});
    assert(s.d.adjusted==1 && s.wire[5]==160 && s.wire[7]==80 && s.wire[10]==2);
    std::vector<uint8_t> passive={1,11,32,7,0,0xe0,1,48,0,0,1};
    s.tx(passive);
    assert(s.wire==passive);
    // A name carried by a real legacy PDU in an extended HCI event.
    std::vector<uint8_t> report={4,62,30,13,1,19,0,1,1,2,3,4,5,6,1,0,255,127,215,0,0,0,0,0,0,0,0,0,4,3,9,65,66};
    s.rx(report);
    std::vector<uint8_t> normal={4,62,16,2,1,0,1,1,2,3,4,5,6,4,3,9,65,66,215};
    assert(s.host==normal && s.d.converted==1 && s.d.connectable==1 && s.d.names==1);
    s.rx(normal); assert(s.host==normal && s.d.legacy==1);
    report[5]=0x33;
    s.rx(report);
    assert(s.host==report && s.d.converted==1);
    report[5]=0x13;
    s.tx({1,65,32,8,0,2,1,1,0xe0,1,48,0});
    assert(s.wire[8]==160 && s.wire[10]==80);
    s.rx(report);
    assert(s.host==report && s.d.converted==1);
    auto corrupt=report; corrupt[28]=0xff;
    s.rx(corrupt); assert(s.host==corrupt && s.d.bad==1);
    // Pass pairing prompts and the user's decision byte for byte. Count
    // authentication/SSP/encryption only when their actual events arrive.
    s.tx({1,1,4,5,0x33,0x8b,0x9e,10,0});
    std::vector<uint8_t> eir(258); eir[0]=4; eir[1]=47; eir[2]=255; eir[3]=1;
    s.rx(eir); s.rx({4,1,1,0});
    assert(s.d.classic==1 && s.d.inquiries==1 && s.d.completed==1);
    assert(s.d.length==10 && s.d.limit==0 && !s.d.strongest);
    eir[17]=uint8_t(-62); s.rx(eir); assert(s.d.strongest==62 && s.d.classic==2);
    std::vector<uint8_t> two(4+2*14); two[0]=4; two[1]=0x22; two[2]=1+2*14; two[3]=2; two[17]=uint8_t(-70); two[31]=uint8_t(-41);
    s.rx(two); assert(s.d.strongest==41 && s.d.classic==4);
    // Write LE Host Support: the byte that must be 0 is, and nothing else changes.
    s.tx({1,0x6d,0x0c,2,1,1}); assert((s.wire==std::vector<uint8_t>{1,0x6d,0x0c,2,1,0}));
    s.rx({4,14,4,1,0x6d,0x0c,0x11}); assert(!s.d.leAnnounced && s.d.cmdError==0x0c6d11);
    s.tx({1,0x6d,0x0c,2,1,1}); s.rx({4,14,4,1,0x6d,0x0c,0}); assert(s.d.leAnnounced==1);
    s.tx({1,0x6d,0x0c,2,0,0}); assert(s.wire[4]==0 && s.wire[5]==0);
    s.rx({4,14,4,1,0x6d,0x0c,0}); assert(!s.d.leAnnounced);
    s.tx({1,0x1a,0x0c,1,3}); assert(s.d.reachable==3);
    std::vector<uint8_t> confirmation={4,0x33,10,1,2,3,4,5,6,0,0,0,0};
    s.rx(confirmation); assert(s.d.prompts==1 && s.host==confirmation);
    std::vector<uint8_t> decline={1,0x2d,4,6,1,2,3,4,5,6};
    s.tx(decline);
    assert(s.wire==decline && !s.d.bonded);
    s.rx({4,0x36,7,5,1,2,3,4,5,6});
    assert(s.d.failures==1 && !s.d.bonded && s.d.last==0x3605);
    s.rx({4,0x36,7,0,1,2,3,4,5,6});
    s.rx({4,6,3,0,1,0});
    s.rx({4,8,4,0,1,0,1});
    assert(s.d.bonded==1 && s.d.auth==1 && s.d.secure==1);
    s.rx({4,5,4,0,1,0,19}); assert(s.d.disconnected==1 && s.d.reason==19);
    Stream le;
    std::vector<uint8_t> conn(30);
    conn[0]=1;conn[1]=0x43;conn[2]=32;conn[3]=26;conn[5]=1;conn[13]=1;
    le.tx(conn);
    assert(le.wire.size()==10 && le.wire[1]==5 && le.wire[2]==32 && !le.d.starts);
    le.rx({4,14,4,1,5,32,0});
    assert(le.wire==conn && le.d.starts==1 && !le.d.links);
    std::vector<uint8_t> link(34);
    link[0]=4;link[1]=62;link[2]=31;link[3]=10;
    le.rx(link); assert(le.d.links==1 && !le.d.bonded);
    s.tx({1,2,4,0});
    assert(s.d.general==1 && s.d.cancelled==1 && s.d.decline==1 && s.d.compares==1);
    assert(s.d.active==2 && s.d.policy==2 && s.d.namedLinks==3);
    auto adv=normal;
    adv.insert(adv.end()-1,{2,1,6,3,3,0x12,0x18});
    adv[2]+=7; adv[13]+=7;
    s.rx(adv);
    assert(s.d.discoverable==1 && s.d.hid==1 && s.d.namedLinks==4 && s.host==adv);
    uint8_t req[]={2,1,0x20,11,0,7,0,6,0,1,0,0,0,0,0,0};
    uint8_t fail[]={2,1,0,6,0,2,0,6,0,5,8};
    s.d.acl(req,sizeof(req),true);
    req[9]=2; s.d.acl(req,sizeof(req),false);
    s.d.acl(fail,sizeof(fail),false);
    for (unsigned i=0;i<sizeof(fail);++i) s.d.acl(fail,i,true);
    fail[2]=0x10; s.d.acl(fail,sizeof(fail),false);
    fail[2]=0; fail[7]=4; s.d.acl(fail,sizeof(fail),false);
    assert(s.d.smpTx==1 && s.d.smpRx==2 && s.d.request==1 && s.d.response==1);
    assert(s.d.rejection==1 && s.d.smpError==8);
    uint8_t dst[258]{},pkt[258]{};
    for (unsigned n=5;n<=258;n++) for (unsigned i=0;i<9;i++) {
        pkt[0]=4; pkt[1]=62; pkt[2]=n-3; pkt[3]=(i&1)?2:13; pkt[4]=i;
        assert(s.d.event(pkt,n,dst)<=sizeof(dst));
    }
    {   // While AirDrop is on the same channels, upstream's limit on scans stands, and ours does not widen them again.
        Stream t;
        x1e_bt_h4_set_coex_enabled(&t.h,true);
        t.d.quiet=true;
        x1e_bt_h4_set_coex_2g(&t.h,true);
        t.tx({1,11,32,7,1,0xe0,1,48,0,0,2});
        const unsigned interval=t.wire[5]|t.wire[6]<<8, window=t.wire[7]|t.wire[8]<<8;
        assert(window==16 && interval>=80 && window*5<=interval && !t.d.adjusted && t.d.spared==1);
        // On a 2.4 GHz network alone they stay as the system wants them.
        x1e_bt_h4_set_coex_2g(&t.h,false);
        const std::vector<uint8_t> wanted={1,11,32,7,1,0xe0,1,48,0,0,2};
        t.tx(wanted);
        assert(t.wire==wanted && t.d.spared==2);
        t.d.quiet=false;
        t.tx(wanted);
        assert(t.wire!=wanted && t.d.adjusted==1);
    }
}
