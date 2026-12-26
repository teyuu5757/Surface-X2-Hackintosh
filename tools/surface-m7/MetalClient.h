// SPDX-License-Identifier: MIT
// 26C60. The IOAccelerator is the provider. No PM4, mappings or addresses
// cross the user boundary. The display holds the only GPU worker.
#pragma once
#ifndef M7_HOST_CLIENT
#include <IOKit/IOUserClient.h>
#include <sys/proc.h>
#endif
#include "MetalBridge.h"

class SurfaceMetalClient : public IOUserClient {
    OSDeclareDefaultStructors(SurfaceMetalClient)
    IOService *display=nullptr;
    m7::Broker *bridge=nullptr;
    bool ws=false;
    unsigned hello=0, receipt=0, drawReceipt=0, commandStep=0, closed=0;

    IOReturn invoke(uint32_t selector,IOExternalMethodArguments *a) {
        using namespace m7;
        auto &b=*bridge;
        if (!a || a->asyncWakePort || a->structureVariableOutputData)
            return kIOReturnBadArgument;
        auto *in=a->structureInputDescriptor,*out=a->structureOutputDescriptor;
        if (!selector || selector==3) {
            if (in || out || a->structureInputSize || a->structureOutputSize)
                return kIOReturnBadArgument;
            if (!selector) {
                if (a->scalarInputCount || a->scalarOutputCount!=1 || !a->scalarOutput)
                    return kIOReturnBadArgument;
                // The first valid selector is evidence of an open port, unlike
                // newUserClient(), which is called before policy approval.
                if (!__atomic_exchange_n(&hello,1u,__ATOMIC_ACQ_REL)) {
                    Broker::add(b.handshakes);
                    if (ws) Broker::add(b.wsHello);
                }
                Broker::add(b.polls);
                unsigned state=Broker::read(b.state);
                bool live=(state==Broker::Open || state==Broker::Leased) && !Broker::read(b.closing);
                if (live) Broker::add(b.livePolls);
                a->scalarOutput[0]=live ? 1 : state==Broker::Cold ? 0:2;
                return kIOReturnSuccess;
            }
            if (!ws || !Broker::read(hello) || a->scalarInputCount!=1 || !a->scalarInput ||
                a->scalarInput[0]>1 || a->scalarOutputCount) return kIOReturnBadArgument;
            // A successful CPU fallback cannot acknowledge a GPU probe.
            unsigned issued=__atomic_exchange_n(&receipt,0u,__ATOMIC_ACQ_REL);
            bool ok=a->scalarInput[0] && issued==Broker::read(b.round)+1;
            Broker::store(b.returned,ok ? 1u:2u);
            return ok || !a->scalarInput[0] ? kIOReturnSuccess:kIOReturnNotReady;
        }
        if (!Broker::read(hello)) return kIOReturnBadArgument;
        // A rate-limited front end sends these aggregate WindowServer
        // counts once a second. They are hints for a time interval, never
        // per-frame receipts, and contain no application resource data.
        if (selector==34) {
            if (in || out || a->structureInputSize || a->structureOutputSize ||
                a->scalarInputCount || a->scalarOutputCount!=16 || !a->scalarOutput)
                return kIOReturnBadArgument;
            if (!b.trace.data) return kIOReturnNotReady;
            auto *v=b.trace.data->auditWS;
            auto pair=[](const unsigned &lo,const unsigned &hi) {
                return uint64_t(Broker::read(lo))|(uint64_t(Broker::read(hi))<<32);
            };
            auto *s=a->scalarOutput;
            for (unsigned i=0;i<6;i++) s[i]=pair(v[i*2],v[i*2+1]);
            s[6]=pair(v[23],v[24]);s[7]=pair(v[25],v[26]);s[8]=pair(v[27],v[28]);
            s[9]=pair(v[29],v[30]);s[10]=pair(v[31],b.pathWS[25]);
            s[11]=pair(b.frontWS[6],b.outWS[8]);s[12]=pair(b.passWS[25],b.passWS[26]);
            s[13]=pair(b.passWS[27],b.outWS[9]);s[14]=pair(v[19],v[20]);
            s[15]=pair(v[21],v[22]);
            return kIOReturnSuccess;
        }
        if (selector==33 || selector==35) {
            if (in || out || a->structureInputSize || a->structureOutputSize ||
                a->scalarInputCount!=1 || !a->scalarInput || a->scalarInput[0]>0xffffffffULL ||
                a->scalarOutputCount!=(selector==33 ? 5u:11u) || !a->scalarOutput) return kIOReturnBadArgument;
            if (!b.trace.data) return kIOReturnNotReady;
            if (selector==35) b.trace.costs(unsigned(a->scalarInput[0]),a->scalarOutput);
            else b.trace.sample(unsigned(a->scalarInput[0]),a->scalarOutput);
            return kIOReturnSuccess;
        }
        // Front-end telemetry never qualifies as a completed shader job.
        // Bounded presence masks, never pointers, bytecode or identifiers.
        if (selector==26) {
            if (!a->scalarInput || a->scalarInputCount!=16 || a->scalarOutputCount ||
                in || out || a->structureInputSize || a->structureOutputSize) return kIOReturnBadArgument;
            for (unsigned i=0;i<16;i++) if (a->scalarInput[i]>>32) return kIOReturnBadArgument;
            auto *masks=ws ? b.masksWS:b.masksApp;
            for (unsigned i=0;i<16;i++)
                __atomic_fetch_or(&masks[i],unsigned(a->scalarInput[i]),__ATOMIC_RELAXED);
            return kIOReturnSuccess;
        }
        if (selector==23) {
            if (!a->scalarInput || a->scalarInputCount!=16 || a->scalarOutputCount ||
                in || out || a->structureInputSize || a->structureOutputSize) return kIOReturnBadArgument;
            for (unsigned i=0;i<16;i++)
                if (a->scalarInput[i]>65535) return kIOReturnBadArgument;
            auto *counts=ws ? b.stagesWS:b.stagesApp;
            for (unsigned i=0;i<16;i++) Broker::increment(counts[i],unsigned(a->scalarInput[i]));
            return kIOReturnSuccess;
        }
        if (selector==22 || selector==24 || selector==25 || selector==27 || selector==28 || selector==29 || selector==30 || selector==31 || selector==32) {
            if (selector==32 && !ws) return kIOReturnBadArgument;
            if (selector==32 && !b.trace.data) return kIOReturnNotReady;
            // io_scalar_inband64_t carries at most 16 values. Validate
            // both lanes in every word before updating either account.
            if (!a->scalarInput || a->scalarInputCount!=16 || a->scalarOutputCount ||
                in || out || a->structureInputSize || a->structureOutputSize) return kIOReturnBadArgument;
            for (unsigned i=0;i<16;i++)
                if (a->scalarInput[i]&0xffff0000ffff0000ULL) return kIOReturnBadArgument;
            auto *counts=selector==32 ? b.trace.data->auditWS:
                         selector==31 ? (ws ? b.passWS:b.passApp):
                         selector==30 ? (ws ? b.whyWS:b.whyApp):
                         selector==29 ? (ws ? b.execWS:b.execApp):
                         selector==28 ? (ws ? b.outWS:b.outApp):
                         selector==27 ? (ws ? b.pathWS:b.pathApp):
                         selector==25 ? (ws ? b.diagWS:b.diagApp):
                         selector==24 ? (ws ? b.routeWS:b.routeApp):(ws ? b.frontWS:b.frontApp);
            for (unsigned i=0;i<16;i++) {
                Broker::increment(counts[i*2],unsigned(a->scalarInput[i]));
                Broker::increment(counts[i*2+1],unsigned(a->scalarInput[i]>>32));
            }
            return kIOReturnSuccess;
        }
        // One private, non-executable data packet. Snapshot the dimensions
        // once. No descriptor, command word or code comes from the caller.
        if (selector==21) {
            if (!in || !out || in==out || !a->scalarInput || a->scalarInputCount!=4 ||
                a->scalarOutputCount) return kIOReturnBadArgument;
            for (unsigned i=0;i<4;i++) if (a->scalarInput[i]>4096) return kIOReturnBadArgument;
            // The low two bits select a reviewed IB, bit 2 doubles the
            // source texel size. Shape::valid rejects every higher bit.
            const unsigned mode=unsigned(a->scalarInput[3]);
            Shape shape{panelWidth,unsigned(a->scalarInput[0]),mode&3,mode>>2,
                        unsigned(a->scalarInput[1]),unsigned(a->scalarInput[2])};
            if (!shape.valid(LayerDraw)) return kIOReturnBadArgument;
            const unsigned tex=shape.layerSourceBytes(), bytes=shape.bytes();
            if (out->getLength()!=bytes || in->getLength()!=4096+tex+bytes ||
                (a->structureInputSize && a->structureInputSize!=in->getLength()) ||
                (a->structureOutputSize && a->structureOutputSize!=bytes)) return kIOReturnBadArgument;
            Broker::add(b.received);
            if (!Broker::read(b.suspended) && Broker::read(b.state)==Broker::Closed) Broker::add(b.demand);
            if (in->prepare()!=kIOReturnSuccess) return kIOReturnNoMemory;
            if (out->prepare()!=kIOReturnSuccess) {in->complete();return kIOReturnNoMemory;}
            IOReturn rc=kIOReturnBusy;
            if (b.claim()) {
                auto *u=b.uniforms;
                rc=kIOReturnBadArgument;
                if (u && b.input && b.output && in->readBytes(0,u,4096)==4096 &&
                    layerData(u,shape) && in->readBytes(4096,b.input,tex)==tex &&
                    in->readBytes(4096+tex,b.output,bytes)==bytes) {
                    rc=kIOReturnIOError;
                    if (b.execute(LayerDraw,shape) && out->writeBytes(0,b.output,bytes)==bytes) {
                        if (shape.x>=2) ++(ws ? b.p.halfWS:b.p.halfApp);
                        if (ws) {++b.p.layerWS; ++b.p.wsDraw;}
                        else ++b.p.layerApp;
                        Broker::add(b.delivered);
                        a->structureOutputDescriptorSize=bytes;
                        rc=kIOReturnSuccess;
                    }
                }
                b.release();
            }
            out->complete();in->complete();
            return rc;
        }
        // Optional, untrusted front-end diagnostics. Never use these to
        // authorize work or to claim that a command ran on this device.
        if (selector==17) {
            if (!ws || !Broker::read(hello) || in || out || a->structureInputSize || a->structureOutputSize ||
                a->scalarInputCount || a->scalarOutputCount!=1 || !a->scalarOutput)
                return kIOReturnBadArgument;
            // Status only, never reserve the ring for a probe. Avoid launching
            // a startup transfer during a busy display import or shutdown.
            unsigned epoch=Broker::read(b.round)+1;
            a->scalarOutput[0]=(Broker::read(b.state)==Broker::Open && !Broker::read(b.suspended) &&
                !Broker::read(b.closing) && epoch==Broker::read(b.round)+1) ? epoch:0;
            return kIOReturnSuccess;
        }
        if (selector==19 || selector==18 || selector==14 || selector==15 || selector==16) {
            if (!ws || !Broker::read(hello) || in || out || a->structureInputSize || a->structureOutputSize ||
                a->scalarOutputCount || !a->scalarInput) return kIOReturnBadArgument;
            if (selector==14 || selector==18 || selector==19) {
                bool timed=selector==19 && a->scalarInputCount==14;
                if ((a->scalarInputCount!=(selector==19 ? 3u:1u) && !(selector==19 && a->scalarInputCount==4) && !timed) || !a->scalarInput[0] || a->scalarInput[0]>0xffffffffULL)
                    return kIOReturnBadArgument;
                unsigned code=0,kinds=0,route=0;
                if (selector==19) {
                    if (!a->scalarInput[1] || a->scalarInput[1]>7 || a->scalarInput[2]>7 ||
                        (a->scalarInput[2]&6)==4) return kIOReturnBadArgument;
                    code=unsigned(a->scalarInput[1]);
                    kinds=unsigned(a->scalarInput[2]);
                    if (timed) {
                        if (unsigned(a->scalarInput[4])!=1u) return kIOReturnBadArgument;
                        for (unsigned i=1;i<20;i++)
                            if (unsigned(a->scalarInput[4+i/2]>>(32*(i&1)))>(i<=10 ? 60000000u:65535u))
                                return kIOReturnBadArgument;
                    }
                    if (a->scalarInputCount>=4) {
                        if (a->scalarInput[3]>31) return kIOReturnBadArgument;
                        route=unsigned(a->scalarInput[3]);
                    }
                }
                if (!b.claim()) return kIOReturnBusy;
                if (b.now) b.noteStore(unsigned(a->scalarInput[0]),b.time(),selector==18 || (code && code<=3),code,kinds,route,
                                       timed ? a->scalarInput+4:nullptr);
                b.release();
                return kIOReturnSuccess;
            }
            if (a->scalarInputCount!=10) return kIOReturnBadArgument;
            for (unsigned i=0;i<10;i++) if (a->scalarInput[i]>65535) return kIOReturnBadArgument;
            for (unsigned i=0;i<10;i++)
                Broker::increment(selector==16 ? b.wsDetail[i]:b.wsStats[i],unsigned(a->scalarInput[i]));
            return kIOReturnSuccess;
        }
        if (selector==6) {
            if (in || out || a->structureInputSize || a->structureOutputSize ||
                a->scalarOutputCount || a->scalarInputCount!=3 || !a->scalarInput)
                return kIOReturnBadArgument;
            for (unsigned i=0;i<3;i++) if (a->scalarInput[i]>65535) return kIOReturnBadArgument;
            if (ws && b.trace.data) for (unsigned i=0;i<3;i++) Broker::increment(b.trace.data->legacyWS[i],unsigned(a->scalarInput[i]));
            Broker::increment(b.legacyRender,unsigned(a->scalarInput[0]));
            Broker::increment(b.legacyCompute,unsigned(a->scalarInput[1]));
            Broker::increment(b.legacyBlit,unsigned(a->scalarInput[2]));
            return kIOReturnSuccess;
        }
        if (selector==20) {
            // Report only a private queue test in this connection's epoch.
            // A late completion from a previous wake cannot acknowledge it.
            const auto *v=a->scalarInput;
            if (!ws || !Broker::read(hello) || in || out || a->structureInputSize ||
                a->structureOutputSize || a->scalarOutputCount || !v || a->scalarInputCount!=6 ||
                !v[0] || v[0]>0xffffffffu || !v[1] || v[1]>3 || v[2]>3 ||
                v[3]>5 || v[4]>3 || v[5]>60000) return kIOReturnBadArgument;
            if (!b.claim()) return kIOReturnBusy;
            auto &p=b.p;
            if (v[0]!=b.round+1 || v[1]!=p.probeAttempt+1 || Broker::read(b.commandAck)) {
                b.release();
                return kIOReturnNotReady;
            }
            p.probeAttempt=unsigned(v[1]);p.probeMask=unsigned(v[2]);
            p.probeStatus=unsigned(v[3]);p.probeMismatch=unsigned(v[4]);p.probeWait=unsigned(v[5]);
            unsigned step=__atomic_exchange_n(&commandStep,0u,__ATOMIC_ACQ_REL);
            bool done=step==2*b.round+2 && v[2]==3 && v[3]==4 && !v[4];
            // A completed, corrupt readback is a hard failure. Only transient
            // conditions may retry with a new queue and two fresh buffers.
            bool stop=v[1]==3 || (v[3]==4 && v[4]) || v[3]==5;
            if (done || stop) Broker::store(b.commandAck,done ? 1u:2u);
            b.release();
            return done || (!stop && (v[2]!=3 || v[3]!=4)) ? kIOReturnSuccess:kIOReturnIOError;
        }
        if (selector==7) {
            if (!ws || in || out || a->structureInputSize || a->structureOutputSize ||
                a->scalarOutputCount || a->scalarInputCount!=1 || !a->scalarInput || a->scalarInput[0]>1)
                return kIOReturnBadArgument;
            unsigned step=__atomic_exchange_n(&commandStep,0u,__ATOMIC_ACQ_REL);
            bool ok=step==2*Broker::read(b.round)+2 && a->scalarInput[0];
            Broker::store(b.commandAck,ok ? 1u:2u);
            return ok || !a->scalarInput[0] ? kIOReturnSuccess:kIOReturnNotReady;
        }
        // Typed MTL render jobs only. No app-supplied shader, PM4 or VA.
        // Probe receipts are private to the same WindowServer connection.
        if (selector==13) {
            if (!ws || in || out || a->structureInputSize || a->structureOutputSize ||
                a->scalarOutputCount || a->scalarInputCount!=1 || !a->scalarInput || a->scalarInput[0]>1)
                return kIOReturnBadArgument;
            unsigned issued=__atomic_exchange_n(&drawReceipt,0u,__ATOMIC_ACQ_REL);
            bool ok=issued==Broker::read(b.round)+1 && a->scalarInput[0];
            Broker::store(b.drawAck,ok ? 1u:2u);
            return ok || !a->scalarInput[0] ? kIOReturnSuccess:kIOReturnNotReady;
        }
        if (selector>=10 && selector<=12) {
            const bool clear=selector==11, probe=selector==12;
            if (!out || in || a->structureInputSize || a->scalarOutputCount ||
                a->scalarInputCount!=(clear ? 1u:0u) ||
                (clear && (!a->scalarInput || a->scalarInput[0]>0xffffffffull)) ||
                (probe && !ws)) return kIOReturnBadArgument;
            auto n=out->getLength();
            if ((a->structureOutputSize && a->structureOutputSize!=n) || n<16384 ||
                n>4194304 || n%4096 || (!clear && n!=16384)) return kIOReturnBadArgument;
            Broker::add(b.received);
            if (out->prepare()!=kIOReturnSuccess) return kIOReturnNoMemory;
            IOReturn rc=kIOReturnBusy;
            if (b.claim()) {
                if (clear) *reinterpret_cast<uint32_t *>(b.input)=uint32_t(a->scalarInput[0]);
                rc=kIOReturnIOError;
                if (b.execute(clear ? MetalClear:MetalDraw,
                              clear ? Shape{1024,unsigned(n/4096)}:Shape{64,64})) {
                    if (probe) ++b.p.probeDraw;
                    if (out->writeBytes(0,b.output,n)==n) {
                        if (probe) Broker::store(drawReceipt,b.round+1);
                        else if (ws) {if (clear) ++b.p.wsClear;else ++b.p.wsDraw;}
                        Broker::add(b.delivered);
                        a->structureOutputDescriptorSize=unsigned(n);
                        rc=kIOReturnSuccess;
                    }
                }
                b.release();
            }
            out->complete();
            return rc;
        }
        const bool test=selector==8 || selector==9;
        const unsigned generation=Broker::read(b.round)*2;
        if (test) {
            unsigned current=Broker::read(commandStep);
            if (!ws || (selector==9 ? current!=generation+1:current>generation)) return kIOReturnBadArgument;
        }
        if (test) selector=selector==8 ? 5:4;
        bool fill=selector==5;
        if ((selector!=1 && selector!=2 && selector!=4 && !fill) || (selector==2 && !ws) ||
            !out || a->scalarOutputCount || (fill ? (in || a->scalarInputCount!=1 ||
            !a->scalarInput || a->scalarInput[0]>255 || a->structureInputSize):
            (!in || in==out || a->scalarInputCount))) return kIOReturnBadArgument;
        auto n=out->getLength();
        if ((!fill && n!=in->getLength()) || n<16384 || n>4u*1024*1024 ||
            (a->structureInputSize && a->structureInputSize!=n) ||
            (a->structureOutputSize && a->structureOutputSize!=n))
            return kIOReturnBadArgument;
        if (test && (n!=16384 || (fill && a->scalarInput[0]!=0x83))) return kIOReturnBadArgument;
        Job job=selector==2 ? SystemCheck:selector==4 ? BufferCopy:fill ? BufferFill:BufferUpload;
        Shape shape{1024,unsigned((n+4095)/4096)};
        if (!shape.valid(job) || (selector==2 && n!=16384)) return kIOReturnBadArgument;
        Broker::add(b.received);
        if (!Broker::read(b.suspended) && Broker::read(b.state)==Broker::Closed) Broker::add(b.demand);
        if (in && in->prepare()!=kIOReturnSuccess) return kIOReturnNoMemory;
        if (out->prepare()!=kIOReturnSuccess) {
            if (in) in->complete();
            return kIOReturnNoMemory;
        }
        IOReturn rc=kIOReturnNotReady;
        if (b.claim()) {
            rc=kIOReturnIOError;
            bool valid=(!test || generation==b.round*2) && (fill || in->readBytes(0,b.input,n)==n);
            if (fill) memset(b.input,unsigned(a->scalarInput[0]),4);
            else if (valid && n<shape.bytes()) memset(b.input+n,0,shape.bytes()-n);
            if (valid && test && !fill) {
                for (unsigned i=0;i<n;i++) if (b.input[i]!=0x83) {
                    valid=false;rc=kIOReturnBadArgument;break;
                }
            }
            if (valid && selector==2) {
                const auto *words=reinterpret_cast<const uint32_t *>(b.input);
                for (unsigned i=0;i<4096;i++)
                    if (words[i]!=(0xff000000u | (i*0x010713u & 0xffffff))) {
                        valid=false;
                        rc=kIOReturnBadArgument;
                        break;
                    }
            }
            bool executed=valid && b.execute(job,shape);
            if (test && executed) {
                if (fill) ++b.p.testFills;
                else ++b.p.testCopies;
            }
            if (executed && out->writeBytes(0,b.output,n)==n) {
                if (test) Broker::store(commandStep,generation+(fill ? 1u:2u));
                a->structureOutputDescriptorSize=unsigned(n);
                Broker::add(b.delivered);
                if (selector==2) {
                    Broker::add(b.wsDelivered);
                    Broker::store(receipt,b.round+1);
                }
                rc=kIOReturnSuccess;
            }
            b.release();
        } else {
            unsigned state=Broker::read(b.state);
            if (state==Broker::Leased || state==Broker::Open) rc=kIOReturnBusy;
        }
        out->complete();
        if (in) in->complete();
        return rc;
    }
public:
    void connect(m7::Broker &b,IOService *owner) {
        char name[32]={};
        proc_selfname(name,sizeof(name));
        ws=!strcmp(name,"WindowServer");
        display=owner; // retained by copyMatchingService until free()
        bridge=&b;
    }
    void attached() {
        m7::Broker::add(bridge->clients);
        if (ws) m7::Broker::add(bridge->ws);
    }
    IOReturn clientClose() override {
        if (!__atomic_exchange_n(&closed,1u,__ATOMIC_ACQ_REL)) {
            if (bridge) m7::Broker::add(bridge->closeCount);
            terminate();
        }
        return kIOReturnSuccess;
    }
    void free() override {
        OSSafeReleaseNULL(display);
        IOUserClient::free();
    }
    IOReturn externalMethod(uint32_t selector,IOExternalMethodArguments *a,IOExternalMethodDispatch *,
                            OSObject *,void *) override {
        if (!bridge || isInactive() || m7::Broker::read(closed) || !display || display->isInactive())
            return kIOReturnNotReady;
        IOReturn rc=invoke(selector,a);
        if (rc!=kIOReturnSuccess) {
            m7::Broker::add(bridge->errors);
            m7::Broker::store(bridge->lastRC,unsigned(rc));
        }
        return rc;
    }
};
OSDefineMetaClassAndStructors(SurfaceMetalClient, IOUserClient)
