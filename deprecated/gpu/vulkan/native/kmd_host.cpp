// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The kernel side of the native route, on the host. Inserted into a test
// process (DYLD_INSERT_LIBRARIES), it answers the IOKit calls of Mesa's Darwin
// backend with the code the kernel runs: NativeService.h for the interface,
// and the window's page tables and ring frame of GpuNative.h. Only the GPU is
// missing: a submission is written to a capture file, with every page of the
// window found by walking those tables, and then counts as completed.
//
//   KMD_CAPTURE   capture file (default kmd-host.rd); the process id is appended
//   KMD_APP=N     rc23: this process is not WindowServer but the application in place N beside it;
//                 KMD_REFUSE=1: there is no place for it
//   KMD_WATCH=1   rc24: what each submission reads is noted, and compared when it ends (kmd_watch.h); no capture
//   KMD_PAGE=4096 27.3-0.0.14: the process is told of pages as small as the Surface's kernel has them, where a surface's memory
//                 ends up to 12 KiB nearer to its last row than on this Mac
//   TU_DARWIN_SERVICE names the IOKit class to stand in for (default IOAccelerator)
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/mach_vm.h>
#include <pthread.h>
#include <signal.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <vector>
#include "../GpuNative.h"
#include "../NativeService.h"
#include "kmd_watch.h"
// The interface tells the driver the window that the page tables have.
static_assert(m7::native::windowStart==m7::nativeUser && m7::native::windowBytes==m7::nativeWindow-m7::nativeReserved);
static_assert(m7::native::appBytes==m7::nativeAppBytes && m7::native::appStart(1)==m7::nativeAppVA(1) &&
              m7::native::appStart(m7::NativeApps::most)==m7::nativeAppVA(m7::NativeApps::most));

namespace {
using namespace m7;
enum { ServiceToken=0x5ad0e001u, ConnectToken=0x5ad0e002u };
// Capture sections, as Mesa's redump format names them.
enum { RdGpuAddr=3, RdCmdstreamAddr=6, RdBufferContents=12, RdChipId=14 };

// Memory with made-up physical addresses, and the way back from them.
// (Never destroyed, like the GPU below: threads of the process still call while it exits.)
auto &physical=*new std::map<uint64_t,std::pair<uint8_t *,uint64_t>>;
uint64_t nextPhysical=0x200000000ull;
uint8_t *hostPage(uint64_t pa) {
    auto it=physical.upper_bound(pa);
    if (it==physical.begin()) return nullptr;
    --it;
    return pa-it->first<it->second.second ? it->second.first+(pa-it->first):nullptr;
}
struct HostMemory {
    uint8_t *data=nullptr;
    uint64_t bytes=0,pa=0;
    bool take(uint64_t n) {
        mach_vm_address_t at=0;
        if (mach_vm_allocate(mach_task_self(),&at,n,VM_FLAGS_ANYWHERE)!=KERN_SUCCESS) return false;
        data=reinterpret_cast<uint8_t *>(at);bytes=n;pa=nextPhysical;
        nextPhysical+=(n+0xfffff)&~0xfffffull;
        physical[pa]={data,n};
        return true;
    }
    void drop() {
        physical.erase(pa);
        mach_vm_deallocate(mach_task_self(),mach_vm_address_t(reinterpret_cast<uintptr_t>(data)),bytes);
        data=nullptr;
    }
};
struct HostPool {
    HostMemory m;
    bool allocate(unsigned n) {return m.take(n);}
    void *ptr(unsigned off) {return m.data+off;}
    uint64_t phys(unsigned off) {return m.pa+off;}
    bool release() {m.drop();return true;}
};
// 27.3-0.0.14: what clients hold of the kernel's memory now, for tests/gpu/surfaces.mm.
uint64_t heldBytes=0;
// 27.3-0.0.15: how often they asked for 4 MiB and more, which takes the kernel some 12 ms on the Surface.
uint64_t largeAsked=0;
struct HostBacking {
    void *allocate(uint64_t bytes) {
        auto *m=new HostMemory;
        if (!m->take((bytes+16383)&~16383ull)) {delete m;return nullptr;}
        __atomic_add_fetch(&heldBytes,m->bytes,__ATOMIC_RELAXED);
        if (bytes>=4u<<20) __atomic_add_fetch(&largeAsked,1,__ATOMIC_RELAXED);
        return m;
    }
    // In runs of 16 pages, so that the service's walk goes from one to the next.
    uint64_t phys(void *memory,unsigned offset,uint64_t &run) {run=0x10000-(offset&0xffff);return static_cast<HostMemory *>(memory)->pa+offset;}
    void free(void *memory) {__atomic_sub_fetch(&heldBytes,static_cast<HostMemory *>(memory)->bytes,__ATOMIC_RELAXED);static_cast<HostMemory *>(memory)->drop();delete static_cast<HostMemory *>(memory);}
    // rc14: the caller's own pages. Here they are this process's, at a "physical" address of their own.
    unsigned borrows=0,views=0,syncs=0;
    void (*onBorrow)(unsigned)=nullptr;     // where a run can be made to end (KMD_DIE=import=N)
    uint64_t syncedBytes=0;
    void *borrow(uint64_t address,uint64_t bytes,bool *readOnly) {
        // Readable at both ends, or it is not the caller's memory.
        vm_region_basic_info_data_64_t info;
        mach_msg_type_number_t count=VM_REGION_BASIC_INFO_COUNT_64;
        mach_vm_address_t at=address;
        mach_vm_size_t size=0;
        mach_port_t object=MACH_PORT_NULL;
        if (mach_vm_region(mach_task_self(),&at,&size,VM_REGION_BASIC_INFO_64,reinterpret_cast<vm_region_info_t>(&info),&count,&object)!=KERN_SUCCESS ||
            at>address || !(info.protection&VM_PROT_READ)) return nullptr;
        if (onBorrow) onBorrow(borrows+1);
        // rc23: a mapping of its own of the same pages. The kernel pins them: they
        // stay when the process gives its memory back before the buffer (as it does while it exits).
        mach_vm_address_t held=0;
        vm_prot_t can=0,may=0;
        if (mach_vm_remap(mach_task_self(),&held,bytes,0,VM_FLAGS_ANYWHERE,mach_task_self(),address,FALSE,&can,&may,VM_INHERIT_NONE)!=KERN_SUCCESS) return nullptr;
        auto *m=new HostMemory;
        m->data=reinterpret_cast<uint8_t *>(uintptr_t(held));m->bytes=bytes;m->pa=nextPhysical;
        nextPhysical+=(bytes+0xfffff)&~0xfffffull;
        physical[m->pa]={m->data,bytes};
        *readOnly=!(info.protection&VM_PROT_WRITE);
        ++borrows;
        return m;
    }
    void *view(void *memory,bool) {++views;return memory;}
    void sync(void *,uint64_t bytes) {++syncs;syncedBytes+=bytes;}
    void giveBack(void *memory,void *,bool) {
        auto *m=static_cast<HostMemory *>(memory);
        m->drop();
        delete m;
    }
    uint64_t now() {return clock_gettime_nsec_np(CLOCK_UPTIME_RAW);}
    void nap(unsigned us) {usleep(us);}
};

// What GpuTrial.h does under the lease, without a GPU behind it.
struct HostGpu {
    NativeSpace<HostPool> space;
    NativeSpace<HostPool,nativeAppRoots,false> own;     // the application's, with KMD_APP
    std::vector<unsigned> ringWords=std::vector<unsigned>((m7::shadow-m7::ring)/4);
    unsigned wptr=277,sequence=0,frames=0,wraps=0,calls=0,maps=0,unmaps=0,writes=0,snooped=0;
    std::map<uint64_t,unsigned> ranges;     // what the client mapped: address and bytes
    FILE *capture=nullptr;
    void section(uint32_t type,const void *data,uint32_t bytes) {
        const uint32_t head[2]={type,bytes};
        fwrite(head,4,2,capture);
        fwrite(data,1,bytes,capture);
    }
    void buffer(uint64_t va,const void *data,uint32_t bytes) {
        const uint32_t where[3]={uint32_t(va),bytes,uint32_t(va>>32)};
        section(RdGpuAddr,where,12);
        section(RdBufferContents,data,bytes);
    }
    // KMD_DIE names one step, as "stage=8" or "submit=15" (the parts of the
    // frame): there this process and the one that started it are killed, as
    // a reset of the machine would leave them, before the step does anything.
    static void dieAt(const char *what,unsigned value) {
        char step[32];
        snprintf(step,sizeof(step),"%s=%u",what,value);
        // KMD_ABORT: this process alone stops, as a fault of its own would stop it.
        const char *alone=getenv("KMD_ABORT");
        if (alone && !strcmp(alone,step)) abort();
        const char *at=getenv("KMD_DIE");
        if (!at || strcmp(at,step)) return;
        kill(getppid(),SIGKILL);
        _exit(137);
    }
    // KMD_FAIL names a step in the same way: there the GPU is "lost", as after
    // a hang, and the service closes for every later process too (the file
    // KMD_FLAG stands for the kernel's state).
    static bool closed() {
        const char *flag=getenv("KMD_FLAG");
        return flag && *flag && !access(flag,F_OK);
    }
    static bool failAt(const char *what,unsigned value) {
        char step[32];
        snprintf(step,sizeof(step),"%s=%u",what,value);
        const char *at=getenv("KMD_FAIL"),*flag=getenv("KMD_FLAG");
        if (!at || strcmp(at,step) || !flag || !*flag) return false;
        if (FILE *f=fopen(flag,"w")) fclose(f);
        return true;
    }
    // KMD_PARTS is a file that stands for what the kernel remembers between
    // processes: which parts its frames have. The script removes it where a
    // machine would have started again.
    static unsigned rememberedParts() {
        unsigned value=NativeFrameAll;
        const char *path=getenv("KMD_PARTS");
        if (FILE *f=path && *path ? fopen(path,"r"):nullptr) {
            if (fscanf(f,"%u",&value)!=1 || (value&~unsigned(NativeFrameMask))) value=NativeFrameAll;
            fclose(f);
        }
        return value;
    }
    unsigned stages=0,parts=rememberedParts(),regWrites=0,kept=0;
    bool linked=false;
    unsigned stage(unsigned which) {
        if (!which || which>nativeStageCount || which==nativeStageSkipped) return 1;
        if (stages>>which&1) return 0;
        if ((which>1 && !(stages&2)) || (which>2 && !(stages&4))) return 1;
        dieAt("stage",which);
        if (closed()) return 2;
        if (failAt("stage",which)) return 3;
        if (which==1) {
            if (unsigned code=build()) return code;
        } else if (which==2) linked=true;
        else regWrites+=nativeStageWrites(1u<<which);
        stages|=1u<<which;
        return 0;
    }
    unsigned setParts(unsigned value) {
        if (value&~unsigned(NativeFrameMask)) return 1;
        // "whole=15": the step that gives the frames their cache invalidations back.
        if ((parts&NativeFrameKeep) && !(value&NativeFrameKeep)) dieAt("whole",value);
        parts=value;
        const char *path=getenv("KMD_PARTS");
        if (FILE *f=path && *path ? fopen(path,"w"):nullptr) {fprintf(f,"%u\n",value);fclose(f);}
        return 0;
    }
    unsigned open() {
        if (linked) return 0;
        // rc20. KMD_STAGES: the service as the test tool left it when it opened the GPU stage by stage
        // (its raw part, 7e), where the kernel keeps what the tool chose. Otherwise the kernel's default.
        const char *left=getenv("KMD_STAGES");
        const unsigned chosen=left && *left ? unsigned(strtoul(left,nullptr,16)) & nativeStagesDefault:nativeStagesDefault;
        for (unsigned which=1;which<=nativeStageCount;which++)
            if (chosen>>which&1) if (unsigned code=stage(which)) return code;
        return 0;
    }
    unsigned build() {
        if (space.ready) return 0;
        if (!space.build([](uint64_t) {return false;})) return 2;
        const char *path=getenv("KMD_CAPTURE");
        char name[1024];
        snprintf(name,sizeof(name),"%s.%d",path && *path ? path:"kmd-host.rd",getpid());
        watching=getenv("KMD_WATCH")!=nullptr;
        if (watching) {
            watch.who=this;
            watch.word=[](void *o,uint64_t va)->const unsigned * {
                const uint64_t leaf=static_cast<HostGpu *>(o)->leaf(va);
                auto *host=(leaf&3)==3 ? hostPage(leaf&0xfffffffff000ull):nullptr;
                return host ? reinterpret_cast<const unsigned *>(host+(va&4092)):nullptr;
            };
        }
        capture=fopen(watching ? "/dev/null":name,"wb");
        if (!capture) abort();
        const uint64_t id=native::chip;
        section(RdChipId,&id,8);
        return 0;
    }
    // The leaf of an address of the client's, or 0. (The kernel's own two pages are not among them.)
    uint64_t leaf(uint64_t va) {
        const uint64_t at=va&~4095ull;
        if (own.ready && own.inside(at,page)) return own.leaf(at);
        return space.ready && space.inside(at,page) ? space.leaf(at):0;
    }
    // rc23: Trial::appMap and its fellows, for the one application this process is.
    unsigned appMap(unsigned app,uint64_t iova,unsigned bytes,unsigned access,uint64_t (*phys)(void *,unsigned),void *who) {
        if (!linked || closed()) return 2;
        if (!own.ready) {
            own.base=nativeAppVA(app);
            if (!own.build([&](uint64_t pa) {return space.mine(pa);})) return 2;
        }
        if (!phys || own.map(iova,bytes,access,[&](unsigned offset) {return phys(who,offset);},[&](uint64_t pa) {return space.mine(pa);})) return 1;
        ++maps;snooped+=(access&2)!=0;
        ranges[iova]=bytes;
        return 0;
    }
    unsigned appUnmap(uint64_t iova,unsigned bytes) {
        if (!linked) return 2;
        if (own.unmap(iova,bytes)) return 1;
        ++unmaps;
        ranges.erase(iova);
        return 0;
    }
    unsigned left=0;
    unsigned appLeave() {
        if (const unsigned code=poll()) return code;
        if (!flights.empty()) return 4;
        for (const auto &r:ranges) unmaps+=r.second!=0;
        ranges.clear();
        own.pages=0;
        ++left;
        return own.release() ? 0:2;
    }
    unsigned map(uint64_t iova,unsigned bytes,unsigned access,uint64_t (*phys)(void *,unsigned),void *who) {
        if (!linked) return 2;
        if (closed()) return 2;
        if (failAt("map",maps+1)) return 3;
        // 27.3-0.0.10: no buffer across a 4 GiB line (patch 0005).
        if (iova>>32!=(iova+bytes-1)>>32) {fprintf(stderr,"KMD HOST a buffer across a 4 GiB line\n");abort();}
        if (!phys || space.map(iova,bytes,access,[&](unsigned offset) {return phys(who,offset);},[](uint64_t) {return false;})) return 1;
        ++maps;snooped+=(access&2)!=0;
        ranges[iova]=bytes;
        return 0;
    }
    unsigned unmap(uint64_t iova,unsigned bytes) {
        if (!linked) return 2;
        if (space.unmap(iova,bytes)) return 1;
        ++unmaps;
        ranges.erase(iova);
        return 0;
    }
    // rc22, KMD_GPU_US=N: a submission ends N microseconds after it was given
    // or after the one before it, and only then writes what it writes. As on
    // the Surface, at most eight are under way.
    bool fresh=true;     // one client for a process: the state between BR and BV is made once
    Watch watch;
    bool watching=false;
    struct Flight {unsigned sequence;uint64_t end;std::vector<std::pair<unsigned *,unsigned>> stores;std::vector<std::pair<unsigned *,const unsigned *>> moves;Watch::Note note;};
    std::deque<Flight> flights;
    uint64_t lastEnd=0;
    unsigned most=0,full=0,drains=0,told=0;
    static uint64_t clock() {return clock_gettime_nsec_np(CLOCK_UPTIME_RAW);}
    static uint64_t took() {
        const char *us=getenv("KMD_GPU_US");
        return us ? strtoull(us,nullptr,10)*1000:0;
    }
    unsigned poll();
    unsigned drain() {
        if (!flights.empty()) ++drains;
        while (!flights.empty()) {
            if (const unsigned code=poll()) return code;
            if (!flights.empty()) usleep(50);
        }
        return 0;
    }
    unsigned submit(const NativeCall *c,unsigned count,unsigned *fence,bool app=false) {
        if (!linked || closed()) return 2;
        if (const unsigned code=poll()) return code;
        if (flights.size()>=(app ? 2u:8u)) {++full;return 4;}
        dieAt("submit",parts);
        if (failAt("submit",parts)) return 3;
        if (!c || !fence || !count || count>nativeMostCalls) return 1;
        for (unsigned i=0;i<count;i++)
            if (!c[i].words || c[i].words>nativeMostWords || (c[i].iova&3) ||
                !(app ? own.mapped(c[i].iova,uint64_t(c[i].words)*4):space.mapped(c[i].iova,uint64_t(c[i].words)*4))) return 1;
        constexpr unsigned capacity=(m7::shadow-m7::ring)/4;
        const unsigned room=nativeFrameWords(count);
        const bool wrap=wptr+room+90+maxPacketWords>capacity;
        const unsigned start=wrap ? 0:wptr;
        const unsigned need=nativeFrame(ringWords.data()+start,room,c,count,sequence+1,parts,fresh);
        fresh=false;
        if (!need) return 3;
        ++sequence;++frames;wraps+=wrap;calls+=count;kept+=(parts&NativeFrameKeep)!=0;
        wptr=start+need;
        // What the GPU could read, by the walk the SMMU would make: each page
        // is fetched through its leaf, by its physical address. A large range
        // is an image, whose texels are of no use to a decoder.
        std::vector<uint8_t> run;
        const auto dump=[&](uint64_t va,unsigned bytes) {
            run.clear();
            for (uint64_t at=va;at<va+bytes;at+=page) {
                const uint64_t leaf=at==nativeEpilogue ? space.leaf(at):this->leaf(at);
                const uint8_t *host=(leaf&3)==3 ? hostPage(leaf&0xfffffffff000ull):nullptr;
                if (!host) abort();
                run.insert(run.end(),host,host+page);
            }
            buffer(va,run.data(),bytes);
        };
        if (!watching) {
            dump(nativeEpilogue,page);
            for (const auto &r:ranges) if (r.second<=(2u<<20)) dump(r.first,r.second);
        }
        buffer(m7::ring+4*start,ringWords.data()+start,need*4);
        const uint32_t where[3]={m7::ring+4*start,need,0};
        section(RdCmdstreamAddr,where,12);
        fflush(capture);
        Flight flight{sequence,0,{},{},{}};
        if (watching) for (unsigned i=0;i<count;i++) watch.follow(flight.note,c[i].iova,c[i].words,Watch::Commands);
        // The one thing a client's commands do here: CP_MEM_WRITE of a single
        // word, as the first packet of a buffer, into a page it may write.
        for (unsigned i=0;i<count && (parts&NativeFrameCalls);i++) {
            const auto word=[&](uint64_t va,bool write)->unsigned * {
                const uint64_t leaf=this->leaf(va);
                if ((leaf&3)!=3 || (write && (leaf&4095)!=sharedPage && (leaf&4095)!=snoopShared)) return nullptr;
                auto *host=hostPage(leaf&0xfffffffff000ull);
                return host ? reinterpret_cast<unsigned *>(host+(va&4092)):nullptr;
            };
            const unsigned *head=word(c[i].iova,false);
            // rc14: and CP_MEM_TO_MEM of a single word, for the tool's check of borrowed pages.
            if (head && c[i].words>=6 && *head==packet(0x73,5) && !*word(c[i].iova+4,false)) {
                const uint64_t to=*word(c[i].iova+8,false)|uint64_t(*word(c[i].iova+12,false))<<32,from=*word(c[i].iova+16,false)|uint64_t(*word(c[i].iova+20,false))<<32;
                unsigned *dst=word(to,true);
                const unsigned *src=word(from,false);
                if (dst && src) {flight.moves.push_back({dst,src});++writes;}
                continue;
            }
            if (!head || c[i].words<4 || *head!=packet(0x3d,3)) continue;
            const uint64_t to=*word(c[i].iova+4,false)|uint64_t(*word(c[i].iova+8,false))<<32;
            if (unsigned *dst=word(to,true)) {flight.stores.push_back({dst,*word(c[i].iova+12,false)});++writes;}
        }
        const uint64_t now=clock();
        lastEnd=flight.end=(lastEnd>now ? lastEnd:now)+took();
        flights.push_back(std::move(flight));
        if (most<flights.size()) most=unsigned(flights.size());
        *fence=sequence;
        return poll();
    }
};
HostGpu &gpu=*new HostGpu;
const NativeGate gate{
    [](void *) {return gpu.open();},
    [](void *,uint64_t iova,unsigned bytes,unsigned access,uint64_t (*phys)(void *,unsigned),void *who) {return gpu.map(iova,bytes,access,phys,who);},
    [](void *,uint64_t iova,unsigned bytes) {return gpu.unmap(iova,bytes);},
    [](void *,const NativeCall *c,unsigned n,unsigned *fence) {return gpu.submit(c,n,fence);},
    [](void *,unsigned which) {return gpu.stage(which);},
    [](void *,unsigned parts) {return gpu.setParts(parts);},
    [](void *) {return gpu.poll();},
    [](void *) {return gpu.drain();},
    // No display here.
    [](void *,const FrameSource &,unsigned) {return 1u;},
    [](void *) {return 1u;},
    [](void *,unsigned) {return 1u;},
    [](void *,unsigned app,uint64_t iova,unsigned bytes,unsigned access,uint64_t (*phys)(void *,unsigned),void *who) {
        return gpu.appMap(app,iova,bytes,access,phys,who);
    },
    [](void *,unsigned,uint64_t iova,unsigned bytes) {return gpu.appUnmap(iova,bytes);},
    [](void *,unsigned,const NativeCall *c,unsigned n,unsigned *fence) {return gpu.submit(c,n,fence,true);},
    [](void *,unsigned) {return gpu.appLeave();}};

Broker broker;
PresentationLog::Data statistics;
unsigned HostGpu::poll() {
    while (!flights.empty() && flights.front().end<=clock()) {
        auto &f=flights.front();
        if (watching) watch.compare(f.note,[&](const Watch::Item &i,bool gone) {
            if (++told<=40) fprintf(stderr,"KMD WATCH submission %u of %u: %s at %llx, %u words, %s\n",f.sequence,sequence,
                                    Watch::name(i.kind),i.va,i.words,gone ? "gone":"changed");
        });
        for (auto &m:f.stores) *m.first=m.second;
        for (auto &m:f.moves) *m.first=*m.second;
        // The three words the frame leaves behind.
        space.status()[0]=space.status()[16]=space.status()[32]=f.sequence;
        // KMD_EARLY=N, the control of KMD_WATCH: the client is told N submissions too early.
        const char *early=getenv("KMD_EARLY");
        const unsigned ahead=early ? unsigned(atoi(early)):0;
        Broker::store(statistics.view.done,f.sequence+ahead<sequence ? f.sequence+ahead:sequence);
        flights.pop_front();
    }
    return 0;
}
NativeService<HostBacking> service;
pthread_mutex_t serviceLock=PTHREAD_MUTEX_INITIALIZER;
unsigned opens=0,refused=0;
bool taken=false;    // one client, as SurfaceNativeClient
bool ended=false;    // rc23: the process is gone, for the kernel; a thread of it that still runs here is told so
// rc16, KMD_COLD_MS=N: the GPU service has not started until N milliseconds
// after the first connection, as on the Surface, where the plug-in in
// WindowServer asks before the service is up.
// rc18, KMD_START_MS=N: and from N milliseconds on the worker is powering
// the GPU up, which the service tells a client that asks.
uint64_t born=0;
void warm() {
    const char *cold=getenv("KMD_COLD_MS");
    if (!cold || HostGpu::closed()) return;
    const uint64_t age=(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)-born)/1000000;
    const bool still=age<strtoull(cold,nullptr,10);
    const char *start=getenv("KMD_START_MS");
    Broker::store(statistics.native.v[NativeStats::Starting],start && still && age>=strtoull(start,nullptr,10) ? 1:0);
    const unsigned state=Broker::read(broker.state);
    if (still && state==Broker::Open) Broker::store(broker.state,Broker::Cold);
    if (!still && state==Broker::Cold) Broker::store(broker.state,Broker::Open);
}
void connect() {
    if (!service.bridge) {
        statistics.gate=&gate;
        broker.trace.data=&statistics;
        broker.trace.stamp=[] {return unsigned(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)/1000);};
        broker.rest=[](unsigned us) {usleep(us);};
        broker.context=&gpu;
        Broker::store(broker.state,HostGpu::closed() ? Broker::Closed:Broker::Open);
        born=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
        service.bridge=&broker;
        service.backing.onBorrow=[](unsigned n) {HostGpu::dieAt("import",n);};
        // rc15, KMD_DESKTOP=N: the boot put WindowServer on the native route, with its pages borrowed the way N,
        // as SurfaceNativeClient::connect() records it for that client.
        if (const char *way=getenv("KMD_DESKTOP")) {
            statistics.nativeRoute=statistics.nativeBorrow=unsigned(atoi(way))&3;
            statistics.nativeDesktop=1;
        }
        service.buffers=static_cast<NativeService<HostBacking>::Buffer *>(calloc(native::mostBuffers,sizeof(NativeService<HostBacking>::Buffer)));
        service.scratch=static_cast<NativeCall *>(calloc(native::mostCalls,sizeof(NativeCall)));
        // rc23, KMD_APP=N: WindowServer had the GPU before this application came to place N.
        if (const char *app=getenv("KMD_APP")) {
            service.app=unsigned(atoi(app));
            if (!service.app || service.app>NativeApps::most || (!HostGpu::closed() && gpu.open())) abort();
        }
    }
    ++opens;
}

bool named(CFDictionaryRef matching) {
    const char *want=getenv("TU_DARWIN_SERVICE");
    auto name=matching ? static_cast<CFStringRef>(CFDictionaryGetValue(matching,CFSTR("IOProviderClass"))):nullptr;
    char text[64]={};
    return name && CFStringGetCString(name,text,sizeof(text),kCFStringEncodingUTF8) && !strcmp(text,want && *want ? want:"IOAccelerator");
}
io_service_t host_IOServiceGetMatchingService(mach_port_t port,CFDictionaryRef matching) {
    if (named(matching)) {CFRelease(matching);return ServiceToken;}
    return IOServiceGetMatchingService(port,matching);
}
kern_return_t host_IOServiceOpen(io_service_t s,task_port_t task,uint32_t type,io_connect_t *connection) {
    if (s!=ServiceToken) return IOServiceOpen(s,task,type,connection);
    if (type!=0x4147) return kIOReturnUnsupported;
    pthread_mutex_lock(&serviceLock);
    const bool busy=taken || getenv("KMD_REFUSE");
    if (busy) ++refused;
    else {taken=true;connect();}
    pthread_mutex_unlock(&serviceLock);
    if (busy) return kIOReturnBusy;
    *connection=ConnectToken;
    return KERN_SUCCESS;
}
kern_return_t host_IOServiceClose(io_connect_t c) {
    if (c!=ConnectToken) return IOServiceClose(c);
    // As clientClose(): whatever the client left is unmapped and freed.
    pthread_mutex_lock(&serviceLock);
    if (service.app) {
        if (!service.closeApp()) abort();
        service.reached=false;
    } else service.close();
    taken=false;
    pthread_mutex_unlock(&serviceLock);
    return KERN_SUCCESS;
}
kern_return_t host_IOObjectRelease(io_object_t o) {
    return o==ServiceToken || o==ConnectToken ? KERN_SUCCESS:IOObjectRelease(o);
}
kern_return_t host_IOConnectCallStructMethod(mach_port_t c,uint32_t selector,const void *in,size_t inBytes,void *out,size_t *outBytes) {
    if (c!=ConnectToken) return IOConnectCallStructMethod(c,selector,in,inBytes,out,outBytes);
    // The inline limit of IOKit for a structure.
    if (inBytes>4096) return kIOReturnBadArgument;
    size_t room=out && outBytes ? *outBytes:0;
    if (__atomic_load_n(&ended,__ATOMIC_ACQUIRE)) return kIOReturnNotReady;
    // As SurfaceNativeClient::externalMethod: a wait does not keep the others out.
    if (const auto *wait=NativeService<HostBacking>::waits(in,inBytes)) {
        const int rc=service.waitFence(wait);
        __atomic_add_fetch(&service.counts[NativeAdrenoMethodWaitFence],1u,__ATOMIC_RELAXED);
        if (outBytes) *outBytes=0;
        return rc;
    }
    pthread_mutex_lock(&serviceLock);
    if (ended) {pthread_mutex_unlock(&serviceLock);return kIOReturnNotReady;}
    warm();
    const int rc=service.tunnel(in,inBytes,out,&room);
    pthread_mutex_unlock(&serviceLock);
    if (outBytes) *outBytes=rc ? 0:room;
    return rc;
}
kern_return_t host_IOConnectMapMemory64(io_connect_t c,uint32_t type,task_port_t task,mach_vm_address_t *address,
                                        mach_vm_size_t *size,IOOptionBits options) {
    if (c!=ConnectToken) return IOConnectMapMemory64(c,type,task,address,size,options);
    pthread_mutex_lock(&serviceLock);
    auto *b=service.find(type);
    auto *m=b ? static_cast<HostMemory *>(b->memory):nullptr;
    kern_return_t rc=m ? KERN_SUCCESS:kIOReturnNotFound;
    // The interface promises a write-combined view: the GPU does not snoop.
    if (m && (options&kIOMapCacheMask)!=kIOMapWriteCombineCache) rc=kIOReturnBadArgument;
    if (!rc && (options&kIOMapAnywhere)) *address=mach_vm_address_t(reinterpret_cast<uintptr_t>(m->data));
    else if (!rc) {
        vm_prot_t now=0,most=0;
        rc=mach_vm_remap(mach_task_self(),address,m->bytes,0,VM_FLAGS_FIXED|VM_FLAGS_OVERWRITE,mach_task_self(),
                         mach_vm_address_t(reinterpret_cast<uintptr_t>(m->data)),FALSE,&now,&most,VM_INHERIT_NONE);
    }
    if (!rc) *size=m->bytes;
    pthread_mutex_unlock(&serviceLock);
    return rc;
}
kern_return_t host_IOConnectUnmapMemory64(io_connect_t c,uint32_t type,task_port_t task,mach_vm_address_t address) {
    return c==ConnectToken ? KERN_SUCCESS:IOConnectUnmapMemory64(c,type,task,address);
}

__attribute__((destructor)) void summary() {
    static const char *names[]={"","query","alloc","map","free","submit","wait","timestamp","status","setmeta","getmeta",
        "newqueue","closequeue","cpumap","cpuunmap","deviceinfo","import","priority","note"};
    if (!opens) return;
    // rc23: the process ends without closing its connection, as most do. The kernel closes it (clientDied()).
    // It does so when no thread of the process runs any more; here some still do, hence ENDED.
    pthread_mutex_lock(&serviceLock);
    __atomic_store_n(&ended,service.app!=0,__ATOMIC_RELEASE);
    if (service.app && taken && !service.closeApp()) abort();
    pthread_mutex_unlock(&serviceLock);
    fprintf(stderr,"KMD HOST opens=%u refused=%u frames=%u calls=%u wraps=%u maps=%u unmaps=%u writes=%u pages=%u peak=%lluKiB live=%u lost=%u kept=%u",
            opens,refused,gpu.frames,gpu.calls,gpu.wraps,gpu.maps,gpu.unmaps,gpu.writes,gpu.space.pages,service.peak>>10,service.live,service.lost,gpu.kept);
    for (unsigned i=1;i<sizeof(names)/sizeof(*names);i++) if (service.counts[i]) fprintf(stderr," %s=%u",names[i],service.counts[i]);
    // rc14: the caller's own pages as buffers.
    fprintf(stderr," asks=%u",statistics.native.v[NativeStats::Asks]);
    fprintf(stderr," borrow=%u borrowed=%u views=%u syncs=%u syncedKiB=%llu snooped=%u lent=%u",statistics.nativeBorrow,service.backing.borrows,
            service.backing.views,service.backing.syncs,service.backing.syncedBytes>>10,gpu.snooped,service.lent);
    // rc22: how far ahead of the GPU the client was.
    fprintf(stderr," flying=%u full=%u drains=%u lagged=%u waitus=%u gapus=%u submitus=%u",gpu.most,gpu.full,gpu.drains,
            statistics.native.v[NativeStats::Lagged],statistics.native.v[NativeStats::WaitUs],statistics.native.v[NativeStats::GapUs],
            statistics.native.v[NativeStats::SubmitUs]);
    if (service.app) {
        const auto &a=statistics.apps.app[service.app-1];
        fprintf(stderr," place=%u ownmib=%u left=%u apprefused=%u turns=%u",service.app,a.ownMiB,gpu.left,a.refused,statistics.apps.turns);
    }
    fputc('\n',stderr);
    if (gpu.watching) {
        fprintf(stderr,"KMD WATCHED odd=%u",gpu.watch.odd);
        for (unsigned k=0;k<Watch::Kinds;k++) fprintf(stderr," | %s %llu changed %llu gone %llu",Watch::name(k),gpu.watch.watched[k],gpu.watch.changed[k],gpu.watch.gone[k]);
        fputc('\n',stderr);
    }
    if (gpu.capture) fclose(gpu.capture);
}
// Without KMD_PAGE the system answers, also with its refusal in a sandbox (sandbox_check.mm).
int host_getpagesize() {
    static const char *said=getenv("KMD_PAGE");
    return said ? atoi(said):getpagesize();
}
long host_sysconf(int name) {
    static const char *said=getenv("KMD_PAGE");
    return said && name==_SC_PAGESIZE ? atoi(said):sysconf(name);
}
#define INTERPOSE(NAME) __attribute__((used,section("__DATA,__interpose"))) const struct {const void *with,*what;} \
    interpose_##NAME={reinterpret_cast<const void *>(host_##NAME),reinterpret_cast<const void *>(NAME)}
INTERPOSE(IOServiceGetMatchingService);
INTERPOSE(IOServiceOpen);
INTERPOSE(IOServiceClose);
INTERPOSE(IOObjectRelease);
INTERPOSE(IOConnectCallStructMethod);
INTERPOSE(IOConnectMapMemory64);
INTERPOSE(IOConnectUnmapMemory64);
INTERPOSE(getpagesize);
INTERPOSE(sysconf);
}
// What the driver holds of the kernel's memory, for a test that has this library inserted.
extern "C" __attribute__((visibility("default"))) uint64_t kmd_host_bytes() {return __atomic_load_n(&heldBytes,__ATOMIC_RELAXED);}
extern "C" __attribute__((visibility("default"))) uint64_t kmd_host_large() {return __atomic_load_n(&largeAsked,__ATOMIC_RELAXED);}
