// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Exercise the production selector and request methods with wired-page mocks.
#include "../../drivers/wifi/WifiScanBridge.h"
#include "../../drivers/wifi/WifiScanResult.h"
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <vector>
using namespace surface6;
using IOReturn = int;
using IOExternalMethodDispatch = void;
struct OSObject {};
enum { kIOReturnSuccess=0, kIOReturnNotReady=-101, kIOReturnVMError=-102, kIOReturnBadArgument=-103,
       kIOReturnNoMemory=-104, kIOReturnNotPrivileged=-105, kIOReturnUnsupported=-106 };
static constexpr uint32_t X1E_SIOCGA80211=0xc02869c9u, X1E_SIOCSA80211=0x802869c8u;
static void *IOMallocData(unsigned n) { return malloc(n); }
static void IOFreeData(void *p, unsigned) { free(p); }
static void IOLockLock(bool *p) { assert(!*p); *p=true; }
static void IOLockUnlock(bool *p) { assert(*p); *p=false; }
struct IOMemoryDescriptor {
    std::vector<uint8_t> bytes;
    bool wired=false,fail=false,partial=false;
    uint32_t getLength() const { return bytes.size(); }
    int prepare() { assert(!wired); if (fail) return kIOReturnVMError; wired=true; return 0; }
    int complete() { assert(wired); wired=false; return 0; }
    unsigned readBytes(unsigned at, void *out, unsigned n) {
        assert(wired && n+at<=bytes.size());
        memcpy(out,bytes.data()+at,n); return n-partial;
    }
    unsigned writeBytes(unsigned at, const void *in, unsigned n) {
        assert(wired && n+at<=bytes.size());
        memcpy(bytes.data()+at,in,n); return n-partial;
    }
};
struct IOExternalMethodArguments {
    IOMemoryDescriptor *structureInputDescriptor=nullptr, *structureOutputDescriptor=nullptr;
    void *structureInput=nullptr,*structureOutput=nullptr;
    uint32_t structureInputSize=0, structureOutputSize=0,structureOutputDescriptorSize=0;
};
static int count=0, missing=-1, stale=-1;
static WifiScanBridge bridge{};
static auto *gWifiScans=&bridge;
static bool gAwdlEnabled=false;
static int regular(unsigned long cmd,void *,void *,uint32_t) {
    assert(cmd==X1E_SIOCSA80211); return 0;
}
static auto gWifiKernelRequest=&regular, gAwdlKernelRequest=&regular;
struct Client {
    bool locked=false, fIsAwdl=false, fAdministrator=true;
    bool *fScanLock=&locked;
    WifiScanCursor fScan{};
    int registerEventAsync(void *) { return -1; }
    int initEventPipe() { return -1; }
    void haltEventPipe() {}
#include "user_client.inc"
};
static int readOne(unsigned &pos,void *out,unsigned bytes) {
    int index=-1;
    int rc=bridge.next(pos,count,[&](int i){ index=i; return i==missing ? -1 : 0; },
                                 [&](){ return index==stale; });
    if (rc) return rc;
    sheng_wifi_scan_result r{};
    r.version=1;
    r.ch.channel=index+1;
    const uint8_t ie[]={1,1,0x82};
    sheng_wifi_scan_result_stamp(&r,ie,sizeof ie,3,100000000,bytes);
    assert(bytes<=sizeof r);
    memcpy(out,&r,bytes);
    return 0;
}
struct Test {
    IOMemoryDescriptor input{},output{};
    Client client;
    unsigned at,selector;
    bool descriptors;
    Test(bool large,bool pages):at(large?0x3c008:0x3c08),selector(large?6:0),descriptors(pages) {
        input.bytes.resize(at+40);
        output.bytes.resize(scanRecordBytes+1);
    }
    int call(unsigned type=11, unsigned room=scanRecordBytes, unsigned length=scanRecordBytes) {
        IOExternalMethodArguments args;
        args.structureInputSize=input.getLength();
        args.structureOutputSize=args.structureOutputDescriptorSize=room;
        if (descriptors) {
            args.structureInputDescriptor=&input;
            args.structureOutputDescriptor=&output;
        } else {
            args.structureInput=input.bytes.data();
            args.structureOutput=output.bytes.data();
        }
        auto put=[&](unsigned i,uint32_t v){ memcpy(input.bytes.data()+i,&v,4); };
        put(0,type==11 ? X1E_SIOCGA80211 : X1E_SIOCSA80211);
        put(4,0); put(at+16,type); put(at+24,length);
        output.bytes.back()=0xa5;
        int rc=client.externalMethod(selector,&args,nullptr,nullptr,nullptr);
        assert(!client.locked && !input.wired && !output.wired && output.bytes.back()==0xa5);
        const auto copied=descriptors ? args.structureOutputDescriptorSize : args.structureOutputSize;
        if (rc==5) assert(copied==0);
        if (!rc && type==11) assert(copied==length);
        return rc;
    }
    unsigned channel() {
        sheng_wifi_scan_result r{};
        memcpy(&r,output.bytes.data(),sizeof r);
        assert(r.version==1 && r.timestamp==97000000 && r.elements_length==3 && r.elements[2]==0x82);
        return r.ch.channel;
    }
};
int main() {
    static_assert(sizeof(sheng_wifi_scan_result)==scanRecordBytes);
    assert(!strncmp(wifiOwner,"airportd",16));
    assert(strncmp(wifiOwner,"airportd,sharingd",16));
    assert(strncmp(wifiOwner,"airportd-helper",16));
    bridge.read=readOne;
    Test a(false,true), b(true,false);
    uint8_t use=0;
    IOExternalMethodArguments args{};
    args.structureOutput=&use; args.structureOutputSize=1;
    assert(!a.client.externalMethod(1,&args,nullptr,nullptr,nullptr) && use==1);
    assert(a.call()==5 && bridge.empty==1);
    count=1;
    assert(!a.call() && a.channel()==1 && a.call()==5 && bridge.lists==1);
    count=4; stale=1;
    assert(!a.call() && a.channel()==1);
    assert(!b.call() && b.channel()==1);
    assert(a.call(11,scanRecordBytes-1)==EMSGSIZE);
    assert(a.call(11,0,0)==EINVAL);
    a.output.partial=true;
    assert(a.call()==kIOReturnVMError);
    a.output.partial=false; a.output.fail=true;
    assert(a.call()==kIOReturnVMError);
    a.output.fail=false; a.input.partial=true;
    assert(a.call()==kIOReturnBadArgument);
    a.input.partial=false;
    missing=2; assert(a.call()==EAGAIN); missing=-1;
    assert(!a.call() && a.channel()==3);
    assert(!b.call() && b.channel()==3);
    assert(!a.call(86) && !a.call() && a.channel()==1);
    assert(!b.call() && b.channel()==4 && b.call()==5 && bridge.longest==3);
    a.client.fAdministrator=false;
    assert(a.call(10)==kIOReturnNotPrivileged && !a.call() && a.channel()==3);
    assert(!a.call() && a.channel()==4 && a.call()==5);
    assert(bridge.lists==3 && bridge.faults==5 && bridge.rejected==4);
    count=129; assert(a.call()==EINVAL);
    count=128; stale=-1;
    for (unsigned i=1;i<=128;++i) assert(!a.call() && a.channel()==i);
    assert(a.call()==5 && bridge.longest==128);
    std::vector<unsigned> events;
    auto post=[&](unsigned event){events.push_back(event);return 0;};
    bridge.notify(true,post);
    bridge.notify(false,post);
    assert((events==std::vector<unsigned>{15,10,10}) && bridge.updates==1 && bridge.done==2);
    bridge.notify(true,[](unsigned event){return event==15 ? EINVAL : 0;});
    assert(bridge.eventError==EINVAL && bridge.done==3 && bridge.updates==1);
}
