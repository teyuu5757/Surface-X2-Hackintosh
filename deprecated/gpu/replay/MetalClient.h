// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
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

    // The caller's pages, wired for one request. withAddressRange() resolves
    // them in the calling task with its own access rights, so a wrong address
    // or a read-only target fails in prepare().
    struct Pages {
        // The target, all loads and images, and the stage.
        static constexpr unsigned most=2+m7::LayerPlan::maxLoads+m7::LayerPlan::maxImages;
        IOMemoryDescriptor *memory[most]{};
        m7::LayerPlan::Place place[most]{};
        unsigned count=0;
        IOMemoryDescriptor *take(const m7::LayerPlan::Place &p,bool write) {
            for (unsigned i=0;!write && i<count;i++) if (place[i].same(p)) return memory[i];
            if (count==most) return nullptr;
            auto *md=IOMemoryDescriptor::withAddressRange(p.address,p.bytes(),
                write ? kIODirectionInOut:kIODirectionOut,current_task());
            if (!md) return nullptr;
            if (md->prepare()!=kIOReturnSuccess) {md->release();return nullptr;}
            place[count]=p;
            return memory[count++]=md;
        }
        ~Pages() {
            for (unsigned i=0;i<count;i++) {memory[i]->complete();memory[i]->release();}
        }
    };
    // The tables of one request, on the heap: below a request the pager, the
    // GPU service and its journal need the 16 KB kernel stack for themselves.
    struct Tables {
        struct Kept {unsigned at,size,offset;};
        struct {unsigned table[m7::LayerPlan::word/4][4];m7::LayerPlan plan;} head;
        m7::Shape shapes[m7::maxBatch];
        IOMemoryDescriptor *loads[m7::LayerPlan::maxLoads]{},*images[m7::LayerPlan::maxImages]{};
        m7::Link link[m7::maxChain];
        Kept kept[m7::maxChain];
        unsigned held[m7::readWindows];    // the image in each window, 0 for a load
        Pages pages;                       // of selector 37: the target, loads, images and the stage
    };
    static_assert(sizeof(Tables::head)==m7::LayerPlan::word*4+sizeof(m7::LayerPlan));
    static_assert(m7::LayerPlan::word/4==m7::maxBatch);
    struct Scratch {
        Tables *t;
        Scratch() : t(static_cast<Tables *>(IOMallocZero(sizeof(Tables)))) {if (t) new (m7::Emplace{t}) Tables;}
        ~Scratch() {if (t) {t->~Tables();IOFree(t,sizeof(Tables));}}
        Scratch(const Scratch &)=delete;
        Scratch &operator=(const Scratch &)=delete;
    };
    static m7::FrameSource pagesOf(IOMemoryDescriptor *md,uint64_t offset=0) {
        m7::FrameSource s;
        s.memory=md;s.offset=offset;
        s.hold=[](void *p) {
            auto *md=static_cast<IOMemoryDescriptor *>(p);
            if (md->prepare()!=kIOReturnSuccess) return false;
            md->retain();
            return true;
        };
        s.drop=[](void *p) {
            auto *md=static_cast<IOMemoryDescriptor *>(p);
            md->complete();
            md->release();
        };
        s.segment=[](void *p,uint64_t off,unsigned &span) {
            IOByteCount length=0;
            uint64_t pa=static_cast<IOMemoryDescriptor *>(p)->getPhysicalSegment(off,&length,kIOMemoryMapperNone);
            span=length>m7::panelBytes ? m7::panelBytes:unsigned(length);
            return pa;
        };
        return s;
    }
    // Compares a rectangle of the private result with the caller's image: all
    // of it the first time a kind of transfer runs, then eight pixels of each.
    struct Witness {
        m7::Broker &b;
        const m7::LayerBatch &batch;
        const unsigned top;
        IOMemoryDescriptor *md;
        const m7::LayerPlan::Place &at;
        unsigned x,y,w,h;                  // in the image
        uint8_t *va=nullptr;               // of the image, if it is written
        unsigned before[8]{};
        uint64_t offset(unsigned i,unsigned j) const {return uint64_t(y+j)*at.pitch+(x+i)*4;}
        uint8_t *result(unsigned i,unsigned j) const {return b.output+(y+j-top)*m7::packedRow+(x+i)*4;}
        void spot(unsigned k,unsigned &i,unsigned &j) const {
            i=(k*2053u+b.p.directs*103u)%w;j=(k*991u+b.p.directs*61u)%h;
        }
        bool get(unsigned i,unsigned j,void *to,unsigned n) const {
            if (!va) return md->readBytes(offset(i,j),to,n)==n;
            memcpy(to,va+offset(i,j),n);
            return true;
        }
        void look(unsigned *to) const {
            for (unsigned k=0,i,j;k<8;k++) {spot(k,i,j);if (!get(i,j,to+k,4)) to[k]=0;}
        }
        // Whole rows, through the unused part of the staging input.
        bool rows(bool snapshot) const {
            for (unsigned j=0;j<h;j++) {
                auto *line=b.input+j*m7::packedRow;
                if (snapshot) {if (!get(0,j,line,w*4)) return false;continue;}
                if (memcmp(line,result(0,j),w*4)) return false;
            }
            return true;
        }
        // The image may change while it is read. Only a difference to pixels
        // that stayed the same is one.
        bool loaded(bool full) const {
            b.expose(b.context,x*4,w*4,y-top,h);
            if (full) {
                if (rows(false)) {b.p.directChecked|=1;return true;}
                for (unsigned j=0;j<h;j++) {
                    unsigned now=0,was=0;
                    for (unsigned i=0;i<w;i++) {
                        memcpy(&was,b.input+j*m7::packedRow+i*4,4);
                        if (!memcmp(&was,result(i,j),4)) continue;
                        if (!get(i,j,&now,4) || now==was) return false;
                    }
                }
                return true;
            }
            unsigned now[8];
            look(now);
            for (unsigned k=0,i,j;k<8;k++) {
                spot(k,i,j);
                if (now[k]==before[k] && memcmp(now+k,result(i,j),4)) return false;
            }
            return true;
        }
        bool stored() const {
            if (!(b.p.directChecked&2)) {
                b.expose(b.context,x*4,w*4,y-top,h);
                if (!rows(true) || !rows(false)) return false;
                b.p.directChecked|=2;
                return true;
            }
            unsigned now[8];
            look(now);
            for (unsigned k=0,i,j;k<8;k++) {
                spot(k,i,j);
                b.expose(b.context,(x+i)*4,4,y+j-top,1);
                if (memcmp(now+k,result(i,j),4)) return false;
            }
            return true;
        }
        // The finished result by the CPU, if the GPU could not deliver it.
        void rescue() const {
            b.expose(b.context,x*4,w*4,y-top,h);
            ++b.p.rescued;
            for (unsigned j=0;j<h;j++) memcpy(va+offset(0,j),result(0,j),w*4);
        }
    };
    enum Refusal : unsigned { NoTarget=1, NoImage=2, NoStage=4, NoWindow=8, BadLoad=16, BadStore=32, LostStore=64 };
    static IOReturn deny(m7::Broker &b,unsigned why,IOReturn rc=kIOReturnNoMemory) {
        ++b.p.directDenied;b.p.directWhy|=why;
        return b.p.error ? kIOReturnIOError:rc;
    }
    // Selector 37. Everything the GPU reads or writes besides the request
    // stays in the caller's own pages. An error means that neither STAGE nor
    // TARGET has the result, and that TARGET was not written.
    IOReturn place(IOMemoryDescriptor *in,IOMemoryDescriptor *out,IOExternalMethodArguments *a) {
        using namespace m7;
        auto &b=*bridge;
        if (!ws) return kIOReturnUnsupported;
        LayerBatch batch;
        if (!in || out || a->structureOutputSize || !a->scalarInput || a->scalarInputCount!=6 ||
            a->scalarOutputCount!=1 || !a->scalarOutput || !batch.set(a->scalarInput) || batch.half) return kIOReturnBadArgument;
        const uint64_t given=in->getLength();
        if (given<LayerBatch::head+4 || given>0x20000000 ||
            (a->structureInputSize && a->structureInputSize!=given)) return kIOReturnBadArgument;
        a->scalarOutput[0]=0;
        Broker::add(b.received);
        if (!Broker::read(b.suspended) && Broker::read(b.state)==Broker::Closed) Broker::add(b.demand);
        if (in->prepare()!=kIOReturnSuccess) return kIOReturnNoMemory;
        struct Finish {
            IOMemoryDescriptor *md;
            ~Finish() {md->complete();}
        } finish{in};
        // Released before IN: wired pages of the caller are in it.
        Scratch scratch;
        if (!scratch.t) return kIOReturnNoMemory;
        auto &t=*scratch.t;
        // Read once. Nothing of it is taken from the caller's memory again.
        auto &head=t.head;
        if (in->readBytes(0,&head,sizeof(head))!=sizeof(head)) return kIOReturnBadArgument;
        const auto &plan=head.plan;
        if (!plan.valid(batch)) return kIOReturnBadArgument;
        auto *shapes=t.shapes;
        for (unsigned i=0;i<batch.jobs;i++) {
            const auto *job=head.table[i];
            const bool image=job[3]>=LayerPlan::imported;
            if (!batch.shape(job,given-LayerBatch::head,shapes[i],image) ||
                (image && !plan.sampled(job,shapes[i]))) return kIOReturnBadArgument;
        }
        // Without a service nothing of the caller is wired: enter() below
        // would refuse it in the same way afterwards.
        {
            const unsigned state=Broker::read(b.state);
            if (state!=Broker::Open && state!=Broker::Leased) return kIOReturnBusy;
        }
        // Wire outside the lease, since this can wait for the pager.
        auto &pages=t.pages;
        IOMemoryDescriptor *target=nullptr;
        auto *loads=t.loads,*images=t.images;
        unsigned missing=0;
        if (plan.store && !(target=pages.take(plan.target,true))) missing=NoTarget;
        for (unsigned i=0;!missing && i<plan.loads;i++)
            if (plan.load[i].memory && !(loads[i]=pages.take(plan.load[i].from,false))) missing=NoImage;
        for (unsigned i=0;!missing && i<plan.images;i++)
            if (!(images[i]=pages.take(plan.image[i],false))) missing=NoImage;
        if (!b.enter(16000,b.queued)) return kIOReturnBusy;
        const auto rc=missing ? deny(b,missing):!b.canPlace() || !b.uniforms || !b.input || !b.output ?
            (b.p.error ? kIOReturnIOError:kIOReturnUnsupported):draw(in,batch,t,target,a);
        b.release();
        return rc;
    }
    // Whole pages under some rows of an image.
    struct Span { unsigned offset,bytes; };
    static Span pagesUnder(const m7::LayerPlan::Place &p,unsigned y,unsigned h) {
        const unsigned first=(y*p.pitch)&~4095u;
        return {first,(((y+h)*p.pitch+4095)&~4095u)-first};
    }
    // The part of selectors 36 and 37 that produces pixels in the private
    // result. PLAN, LOADS and IMAGES are set for selector 37 only. Selector 36
    // has the caller's pixels in place already, written by background().
    struct Request {
        IOMemoryDescriptor *in;
        const m7::LayerBatch &batch;
        const unsigned (*table)[4];
        const m7::Shape *shapes;
        unsigned begun;
        const m7::LayerPlan *plan=nullptr;
        IOMemoryDescriptor *const *loads=nullptr,*const *images=nullptr;
        IOMemoryDescriptor *out=nullptr;     // of selector 36, also its background
        Tables *scratch=nullptr;             // of chained()
        unsigned image(unsigned i) const {return plan ? plan->sampled(table[i],shapes[i]):0;}
        // Of all jobs that sample image K-1.
        unsigned texels(unsigned k) const {
            unsigned most=0;
            for (unsigned i=0;i<batch.jobs;i++)
                if (image(i)==k && shapes[i].layerSourceBytes()>most) most=shapes[i].layerSourceBytes();
            return (most+4095)&~4095u;
        }
    };
    bool background(const Request &r) const {
        const auto &batch=r.batch;
        const unsigned row=batch.row(),left=batch.left(),bytes=batch.bytes();
        bridge->loose=true;
        if (bytes==row && batch.pitch==row) return r.out->readBytes(0,bridge->output,batch.rows*row)==batch.rows*row;
        for (unsigned y=0;y<batch.rows;y++)
            if (r.out->readBytes(y*batch.pitch+left,bridge->output+y*row+left,bytes)!=bytes) return false;
        return true;
    }
    // One submission for each job. MOVED: bytes of texels, copied by the CPU
    // for selector 36 and left in place for selector 37.
    IOReturn stepped(const Request &r,unsigned &done,uint64_t &moved) {
        using namespace m7;
        auto &b=*bridge;
        const auto &batch=r.batch;
        for (unsigned i=0;r.plan && i<r.plan->loads;i++) {
            const auto &l=r.plan->load[i];
            const auto shape=LayerPlan::shape(l,r.plan->top);
            b.span.color=l.color;
            if (!l.memory) {
                if (!b.execute(LayerFill,shape)) return deny(b,NoWindow);
                continue;
            }
            Witness check{b,batch,r.plan->top,r.loads[i],l.from,l.x,l.y,l.w,l.h};
            const bool full=!(b.p.directChecked&1);
            if (full) {if (!check.rows(true)) return deny(b,BadLoad);}
            else check.look(check.before);
            const auto span=pagesUnder(l.from,l.y,l.h);
            if (!b.place(b.context,ImportWindow,pagesOf(r.loads[i],span.offset),span.bytes)) return deny(b,NoWindow);
            const bool ran=b.execute(LayerLoad,shape);
            if (!b.p.error) b.lift(b.context,ImportWindow);
            if (!ran || b.p.error) return deny(b,NoWindow);
            if (!check.loaded(full)) {++b.p.directBad;b.p.directOff=1;return deny(b,BadLoad);}
            moved+=uint64_t(l.w)*l.h*4;
        }
        unsigned mapped=0,at=~0u,size=0;
        IOReturn rc=kIOReturnSuccess;
        while (done<batch.jobs) {
            const auto *job=r.table[done];
            const auto &shape=r.shapes[done];
            const unsigned image=r.image(done),tex=shape.layerSourceBytes();
            if (r.in->readBytes(4096*(done+1),b.uniforms,4096)!=4096 || !layerData(b.uniforms,shape) ||
                !batch.inside(b.uniforms)) {rc=kIOReturnBadArgument;break;}
            if (image!=mapped) {
                if (mapped && !b.lift(b.context,ImageWindow)) {mapped=0;rc=deny(b,NoWindow);break;}
                mapped=0;
                if (image && !b.place(b.context,ImageWindow,pagesOf(r.images[image-1]),r.texels(image))) {
                    rc=deny(b,NoWindow);break;
                }
                mapped=image;
                if (image) {++b.p.images;moved+=tex;}
            }
            const bool fresh=!image && (at!=job[3] || size<tex);
            if (fresh) {
                if (r.in->readBytes(LayerBatch::head+uint64_t(job[3])*4,b.input,tex)!=tex) {rc=kIOReturnBadArgument;break;}
                at=job[3];size=tex;
                if (!r.plan) moved+=tex;
            }
            // The last job is only known when it starts. Look at the queue
            // now, so that the result is cached for one exit.
            const bool last=done+1==batch.jobs || b.giveWay(b.time()-r.begun);
            b.span={batch.left(),batch.bytes(),!r.plan && !done,!r.plan && last,fresh,image!=0};
            if (!b.execute(LayerDraw,shape)) {rc=kIOReturnIOError;break;}
            b.loose=false;
            ++done;
            if (last) break;
        }
        b.span={};
        if (mapped && !b.p.error && !b.lift(b.context,ImageWindow) && !rc) rc=deny(b,NoWindow);
        return rc;
    }
    // The same with as few submissions as the budget of one allows.
    IOReturn chained(const Request &r,unsigned &done,uint64_t &moved) {
        using namespace m7;
        auto &b=*bridge;
        const auto &batch=r.batch;
        const unsigned loads=r.plan ? r.plan->loads:0;
        unsigned loaded=0;
        if (!r.scratch) return kIOReturnNoMemory;
        auto &link=r.scratch->link;
        auto &kept=r.scratch->kept;
        auto &held=r.scratch->held;
        for (bool last=false;!last;) {
            for (auto &l:link) l=Link{};
            unsigned n=0,texels=0,packed=0,open=0;
            uint64_t work=0;
            IOReturn rc=kIOReturnSuccess;
            // False if the job has to wait for the next submission.
            const auto fits=[&](uint64_t cost) {
                if (n && work+cost>programBudget) return false;
                work+=cost;
                return true;
            };
            const auto map=[&](IOMemoryDescriptor *md,Span s,unsigned image) {
                if (!b.place(b.context,readWindow(open),pagesOf(md,s.offset),s.bytes)) {rc=deny(b,NoWindow);return false;}
                held[open++]=image;
                return true;
            };
            for (;n<maxChain && loaded<loads;n++,loaded++) {
                const auto &l=r.plan->load[loaded];
                if (n && l.memory && open==readWindows) break;
                if (!fits(uint64_t(l.w)*l.h*7)) break;
                link[n].job=l.memory ? LayerLoad:LayerFill;
                link[n].shape=LayerPlan::shape(l,r.plan->top);
                link[n].color=l.color;
                if (!l.memory) continue;
                link[n].window=readWindow(open);
                if (!map(r.loads[loaded],pagesUnder(l.from,l.y,l.h),0)) break;
                moved+=uint64_t(l.w)*l.h*4;
            }
            unsigned drawn=0;
            for (;!rc && loaded==loads && n<maxChain && done+drawn<batch.jobs;n++,drawn++) {
                const unsigned i=done+drawn,tex=r.shapes[i].layerSourceBytes(),image=r.image(i);
                const auto *job=r.table[i];
                auto &l=link[n];
                // In place in the memory of the kernel, and only then checked.
                auto *u=reinterpret_cast<unsigned *>(b.lanes+n*laneBytes+laneData);
                if (r.in->readBytes(4096*(i+1),u,4096)!=4096 || !layerData(u,r.shapes[i]) ||
                    !batch.inside(u)) {rc=kIOReturnBadArgument;break;}
                unsigned k=0;
                if (image) while (k<open && held[k]!=image) k++;
                else while (k<texels && (kept[k].at!=job[3] || kept[k].size<tex)) k++;
                const bool fresh=k==(image ? open:texels);
                if (n && fresh && (image ? open==readWindows:tex>panelBytes-packed)) break;
                if (!fits(layerWork(u,r.shapes[i]))) break;
                l.job=LayerDraw;l.shape=r.shapes[i];l.textured=l.shape.x<4 ? u[26]:u[1];
                if (image) {
                    l.window=readWindow(k);
                    if (!fresh) continue;
                    if (!map(r.images[image-1],{0,r.texels(image)},image)) break;
                    ++b.p.images;moved+=tex;
                    continue;
                }
                if (fresh) {
                    if (r.in->readBytes(LayerBatch::head+uint64_t(job[3])*4,b.input+packed,tex)!=tex) {rc=kIOReturnBadArgument;break;}
                    kept[texels++]={job[3],tex,packed};
                    l.fresh=tex;
                    packed+=(tex+4095)&~4095u;
                    if (!r.plan) moved+=tex;
                }
                l.offset=kept[k].offset;
            }
            if (!rc) {
                last=done+drawn==batch.jobs || (done+drawn && b.giveWay(b.time()-r.begun));
                b.span={batch.left(),batch.bytes(),!r.plan && !done,!r.plan && last,true};
                if (!b.execute(link,n)) rc=kIOReturnIOError;
                else {done+=drawn;b.loose=false;}
                b.span={};
            }
            while (open && !b.p.error) if (!b.lift(b.context,readWindow(--open)) && !rc) rc=deny(b,NoWindow);
            if (rc) return rc;
        }
        return kIOReturnSuccess;
    }
    // Of the window of the private result: all of a small one, evenly spaced
    // rows of a large one.
    uint64_t digest(const Request &r) const {
        using namespace m7;
        const auto &batch=r.batch;
        const unsigned step=1+(batch.rows*batch.bytes()>>20);
        uint64_t sum=0xcbf29ce484222325ull;
        for (unsigned y=0;y<batch.rows;y+=step) {
            if (r.plan) bridge->expose(bridge->context,batch.left(),batch.bytes(),y,1);
            const auto *row=reinterpret_cast<const unsigned *>(bridge->output+y*batch.row()+batch.left());
            for (unsigned i=0;i<batch.bytes()/4;i++) sum=(sum^row[i])*0x100000001b3ull;
        }
        return sum;
    }
    // Several jobs behind each other without the CPU in between have not been
    // measured on this GPU yet. So the first request, and some later ones, are
    // drawn both ways from the same background. A difference ends the use of
    // chains, unless the images themselves changed in the meantime.
    IOReturn produce(const Request &r,bool allowed,unsigned &done,uint64_t &moved) {
        using namespace m7;
        auto &b=*bridge;
        if (!allowed || !b.canChain() || (r.plan ? r.plan->loads:0)+r.batch.jobs<2) return stepped(r,done,moved);
        if (!b.chainDue()) return chained(r,done,moved);
        if (const auto rc=stepped(r,done,moved)) return rc;
        if (done<r.batch.jobs) return kIOReturnSuccess;
        const auto want=digest(r);
        uint64_t again=0;
        unsigned count=0;
        if (r.out && !background(r)) return kIOReturnBadArgument;
        if (const auto rc=chained(r,count,again)) return rc;
        if (count<r.batch.jobs) {done=count;return kIOReturnSuccess;}
        if (digest(r)==want) {++b.p.chainChecked;return kIOReturnSuccess;}
        count=0;
        if (r.out && !background(r)) return kIOReturnBadArgument;
        if (const auto rc=stepped(r,count,again)) return rc;
        done=count;
        if (count==r.batch.jobs && digest(r)==want) b.p.chainOff=1;
        return kIOReturnSuccess;
    }
    // Under the lease.
    IOReturn draw(IOMemoryDescriptor *in,const m7::LayerBatch &batch,Tables &t,IOMemoryDescriptor *target,
                  IOExternalMethodArguments *a) {
        using namespace m7;
        auto &b=*bridge;
        const auto &plan=t.head.plan;
        auto &pages=t.pages;
        const unsigned begun=b.time();
        ++b.p.directs;
        if (b.loose) {b.settle(b.context);b.loose=false;}
        uint64_t kept=0;                   // bytes that did not cross the CPU
        const auto lost=[&](unsigned why) {return deny(b,why);};
        Request work{in,batch,t.head.table,t.shapes,begun,&plan,t.loads,t.images};
        work.scratch=&t;
        unsigned done=0;
        // Without a chain once in a while: only between two jobs can a load be
        // compared with the image it came from.
        if (const auto rc=produce(work,(b.p.directs&15)!=0,done,kept)) return b.p.error ? kIOReturnIOError:rc;
        const bool visible=plan.store && done==batch.jobs;
        const auto &to=visible ? plan.target:plan.stage;
        auto *md=visible ? target:pages.take(to,true);
        if (!md) return lost(NoStage);
        struct View {
            IOMemoryMap *map;
            ~View() {OSSafeReleaseNULL(map);}
        } view{md->createMappingInTask(kernel_task,0,kIOMapAnywhere)};
        if (!view.map || !view.map->getVirtualAddress()) return lost(NoStage);
        Witness check{b,batch,plan.top,md,to,batch.x,plan.top,batch.width,batch.rows};
        check.va=reinterpret_cast<uint8_t *>(view.map->getVirtualAddress());
        const auto tidy=[&] {
            b.tidy(b.context,check.va+uint64_t(plan.top)*to.pitch+batch.left(),to.pitch,batch.bytes(),batch.rows);
        };
        tidy();
        const auto span=pagesUnder(to,plan.top,batch.rows);
        if (!b.place(b.context,ExportWindow,pagesOf(md,span.offset),span.bytes)) return lost(NoWindow);
        // From here on the result is complete, and may be visible in part.
        bool ok=b.execute(LayerStore,plan.stored(batch,to));
        if (!b.p.error) b.lift(b.context,ExportWindow);
        tidy();
        if (!ok) deny(b,LostStore);
        else if (!check.stored()) {
            ok=false;++b.p.directBad;b.p.directOff=1;b.p.directWhy|=BadStore;
        } else kept+=uint64_t(batch.width)*batch.rows*4;
        if (!ok) check.rescue();
        ++b.p.batches;
        if (done<batch.jobs) ++b.p.yields;
        b.p.layerWS+=done;b.p.wsDraw+=done;
        b.p.directKiB+=unsigned(kept/1024);
        Broker::add(b.delivered);
        a->scalarOutput[0]=done;
        return kIOReturnSuccess;
    }
    IOReturn invoke(uint32_t selector,IOExternalMethodArguments *a) {
        using namespace m7;
        auto &b=*bridge;
        if (!a || a->asyncWakePort || a->structureVariableOutputData)
            return kIOReturnBadArgument;
        // rc24: beside the native route this interface only tells when frames
        // reached the panel, which is what SurfaceDrag asks. The GPU and the
        // frames on their way are WindowServer's there (NativeService.h).
        if (reading && selector && selector!=33 && selector!=34 && selector!=35) return kIOReturnNotPermitted;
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
            // The low two bits and bit 3 select a reviewed IB, bit 2 doubles
            // the source texel size.
            const unsigned mode=unsigned(a->scalarInput[3]);
            if (mode>15) return kIOReturnBadArgument;
            Shape shape{panelWidth,unsigned(a->scalarInput[0]),(mode&3)|(mode>>1&4),mode>>2&1,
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
            if (b.enter(16000,b.queued)) {
                auto *u=b.uniforms;
                rc=kIOReturnBadArgument;
                b.loose=true;
                if (u && b.input && b.output && in->readBytes(0,u,4096)==4096 &&
                    layerData(u,shape) && in->readBytes(4096,b.input,tex)==tex &&
                    in->readBytes(4096+tex,b.output,bytes)==bytes) {
                    rc=kIOReturnIOError;
                    if (b.execute(LayerDraw,shape) && !(b.loose=false) && out->writeBytes(0,b.output,bytes)==bytes) {
                        if (shape.x&2) ++(ws ? b.p.halfWS:b.p.halfApp);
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
        // Several draws of one pass. The caller's pixels cross once in each
        // direction, a source only when it changes. scalarOutput: jobs done.
        if (selector==37) return place(in,out,a);
        if (selector==36) {
            LayerBatch batch;
            if (!in || !out || in==out || !a->scalarInput || a->scalarInputCount!=6 ||
                a->scalarOutputCount!=1 || !a->scalarOutput || !batch.set(a->scalarInput)) return kIOReturnBadArgument;
            const uint64_t given=in->getLength(),n=batch.output();
            if (out->getLength()!=n || given<LayerBatch::head+4 || given>0x20000000 ||
                (a->structureInputSize && a->structureInputSize!=given) ||
                (a->structureOutputSize && a->structureOutputSize!=n)) return kIOReturnBadArgument;
            a->scalarOutput[0]=0;
            Broker::add(b.received);
            if (!Broker::read(b.suspended) && Broker::read(b.state)==Broker::Closed) Broker::add(b.demand);
            if (in->prepare()!=kIOReturnSuccess) return kIOReturnNoMemory;
            if (out->prepare()!=kIOReturnSuccess) {in->complete();return kIOReturnNoMemory;}
            Scratch scratch;
            IOReturn rc=scratch.t ? kIOReturnBusy:kIOReturnNoMemory;
            if (scratch.t && b.enter(16000,b.queued)) {
                const unsigned begun=b.time(),row=batch.row(),left=batch.left(),bytes=batch.bytes();
                const bool whole=bytes==row && batch.pitch==row;
                auto &table=scratch.t->head.table;
                auto *shapes=scratch.t->shapes;
                unsigned done=0;
                bool ok=b.uniforms && b.input && b.output &&
                    in->readBytes(0,table,sizeof(table))==sizeof(table);
                // Dimensions are used from this copy only.
                for (unsigned i=0;ok && i<batch.jobs;i++)
                    ok=batch.shape(table[i],given-LayerBatch::head,shapes[i]);
                uint64_t moved=batch.rows*uint64_t(bytes);
                Request work{in,batch,table,shapes,begun};
                work.out=out;
                work.scratch=scratch.t;
                rc=kIOReturnBadArgument;
                ok=ok && background(work);
                if (ok) {rc=produce(work,true,done,moved);ok=!rc;}
                if (ok && whole) ok=out->writeBytes(0,b.output,batch.rows*row)==batch.rows*row;
                else for (unsigned y=0;ok && y<batch.rows;y++)
                    ok=out->writeBytes(y*batch.pitch+left,b.output+y*row+left,bytes)==bytes;
                if (ok) {
                    ++b.p.batches;
                    if (done<batch.jobs) ++b.p.yields;
                    b.p.batchKiB+=unsigned((moved+batch.rows*uint64_t(bytes)+1023)/1024);
                    if (batch.half) (ws ? b.p.halfWS:b.p.halfApp)+=done;
                    if (ws) {b.p.layerWS+=done;b.p.wsDraw+=done;}
                    else b.p.layerApp+=done;
                    Broker::add(b.delivered);
                    a->scalarOutput[0]=done;
                    a->structureOutputDescriptorSize=unsigned(n);
                    rc=kIOReturnSuccess;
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
            if (!b.trace.data) return kIOReturnNotReady;
            auto *counts=selector==16 ? b.trace.data->wsDetail:b.trace.data->wsStats;
            for (unsigned i=0;i<10;i++) Broker::increment(counts[i],unsigned(a->scalarInput[i]));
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
        if (b.enter(8000,b.queued)) {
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
    bool reading=false;
public:
    void connect(m7::Broker &b,IOService *owner,bool only=false) {
        reading=only;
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
        // Draw requests reach the pager and the GPU service from here.
        m7::StackGauge gauge;
        const bool measured=(selector==36 || selector==37) && m7::armStack(gauge);
        IOReturn rc=invoke(selector,a);
        if (measured && bridge->trace.data) m7::Broker::least(bridge->trace.data->callerStack,gauge.low());
        if (rc!=kIOReturnSuccess) {
            m7::Broker::add(bridge->errors);
            m7::Broker::store(bridge->lastRC,unsigned(rc));
        }
        return rc;
    }
};
OSDefineMetaClassAndStructors(SurfaceMetalClient, IOUserClient)
