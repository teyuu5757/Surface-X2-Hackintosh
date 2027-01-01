// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// SurfaceNative: the off-screen test of the native route, stage 1.
//
// Opened as an app it runs four parts, each in a process of its own so that
// one that stops cannot take the others or the report with it:
//   raw      the kernel interface alone: buffers, mappings, three submissions
//            of hand-written commands, the last of which writes memory;
//   cpu      eight scenes drawn by the CPU renderer (lavapipe);
//   gpu-*    the same scenes drawn by Mesa's Adreno driver (Turnip) through
//            the kernel interface, with direct rendering first.
// Then it compares the GPU's pixels with the CPU's, one by one, and writes a
// report to ~/Library/Logs. The scenes use whole-pixel rectangles, colours
// that are exact in 8 bits and unfiltered texels, so two correct renderers
// agree exactly, except in the three blended scenes by one code at most.
// On a Mac the same binary runs the cpu part, and the gpu parts against the
// host stand-in of the kernel (stage1.sh).
//
// rc7. The first run on the Surface reset the machine and left no record of
// where. Now every step is named in a file, all the way on the medium, before
// it is taken; the kernel's window is opened one stage at a time and the first
// frames grow part by part. A run that finds an earlier run ended inside a
// step leaves that step out, or stops if nothing can be done without it.
//
// rc8. That run came through everything up to the first submission after the
// CP's privileged access was switched on (stage 7), and reset there. Stage 7
// is skipped now. The scenes come before register protection (stages 8, 9),
// which is tried at the end, in a part of its own, followed by the scenes
// once more under protection. Every line of the steps file has the time.
//
// rc9. On the Surface rc8 drew every scene: tiled rendering matched the CPU
// pixel for pixel, direct rendering lost blocks. Two kernel stages are new:
// 10, the layout mode registers of tiled surfaces, and 11, the colour cache
// control. Direct rendering is drawn three times in one run: before both
// (gpu-direct-a), after stage 10 (gpu-direct-b) and after stage 11
// (gpu-direct), so the report shows what each of them changes.
//
// rc10. Neither stage changed direct rendering. Its errors were all in the
// part of the image that is read first, and showed what memory had held
// earlier: the picture may be right and only read too soon, before the colour
// cache is written back. So every GPU part reads each scene twice: with the
// drawing, as before, and once more in a submission of its own (the "-late"
// images). Direct rendering is also drawn with the driver waiting at every
// flush (gpu-direct-sync), with every cache written back and dropped at every
// flush (gpu-direct-flush), and with kernel frames that do not end by
// invalidating the colour cache (gpu-direct-keep, between the parts "keep"
// and "restore"). The two stages of rc9 come after these comparisons.
//
// rc11. Read in a submission of its own, every picture of rc10 was right; and
// the driver's own source shows why the other read was not: this program never
// told Vulkan that the copy depends on the render pass before it, so the
// driver owed it no wait. Now the dependency is declared, in the render pass
// (the default) or with a barrier after it ("-barrier"); the parts ending in
// "-nosync" keep the old, undeclared order as a control. A fifth scene draws
// into one image and samples it in a second pass of the same command buffer,
// which is what a window server does all the time. Each scene's command
// buffer is then submitted eight more times, for its time.
//
// rc12. With the dependency declared every configuration matched on the
// Surface; stage 1 is done. This is the first step of stage 2: the same five
// scenes in Metal, through the front end the desktop uses today (XnuCpuMetal:
// Metal -> metal2vulkan -> Vulkan), once over its own CPU renderer
// ("metal-cpu") and then over Mesa's Adreno driver and the kernel's interface
// ("metal-direct", "-direct-ubwc", "-tiled", "-default"). Nothing is shown on
// screen and WindowServer is not involved. The pictures over the GPU are
// compared with those over the CPU, pixel for pixel, read with the drawing
// and read later, as before. Whether the front end declares what its reads
// depend on is what the first of the two reads shows.
#include "../../../platform/Version.h"
#import <Cocoa/Cocoa.h>
#import <IOKit/IOKitLib.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <signal.h>
#include <execinfo.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <vulkan/vulkan.h>
#import <Metal/Metal.h>
#import <IOSurface/IOSurface.h>
#include "shaders_spv.h"

enum { Version=51 };
static FILE *trail;
// What a reset leaves is what the medium has: fsync alone stops at the
// drive's own cache.
static void durable(int fd) {if (fcntl(fd,F_FULLFSYNC)) fsync(fd);}
static void say(const char *format,...) __attribute__((format(printf,1,2)));
static void say(const char *format,...) {
    va_list ap;
    va_start(ap,format);
    vfprintf(trail ?: stderr,format,ap);
    va_end(ap);
    fputc('\n',trail ?: stderr);
    fflush(trail ?: stderr);
    if (trail) durable(fileno(trail));
}
// ---- steps: one file for all runs. "B run step" is on the medium before the
// step begins and "E run step code" follows it; "F run" ends a run. A run
// whose last line is a B ended there, with the whole machine: a process that
// only dies is followed by a line of the one that started it.
enum { MostLost=48, MostRuns=64 };
static int stepsFd=-1;
static char runId[20]="0",stepNow[72],lost[MostLost][72],failed[MostLost][72];
static unsigned lostCount,failedCount;
static void stepsPath(char *path,size_t size) {
    const char *given=getenv("SURFACE_NATIVE_STEPS"),*home=getenv("HOME");
    if (given && *given) snprintf(path,size,"%s",given);
    else snprintf(path,size,"%s/Library/Logs/SurfaceNative-" SURFACE_VERSION "-steps.log",home && *home ? home:"/tmp");
}
static void stepsLoad(void) {
    char path[1024],line[200];
    stepsPath(path,sizeof(path));
    FILE *f=fopen(path,"r");
    if (f) {
        static char runs[MostRuns][20],last[MostRuns][80];
        unsigned count=0;
        while (fgets(line,sizeof(line),f)) {
            char kind=0,run[20]={0},step[72]={0};
            int code=0;
            if (sscanf(line,"%c %19s %71s %d",&kind,run,step,&code)<2 || (kind!='B' && kind!='E' && kind!='F')) continue;
            // A part of an earlier run that ended badly by itself (3: it stopped
            // before trying, 5: the service was closed already).
            if (kind=='E' && strcmp(run,runId) && !strncmp(step,"part:",5) && code && code!=3 && code!=5) {
                unsigned k=0;
                while (k<failedCount && strcmp(failed[k],step)) ++k;
                if (k==failedCount && failedCount<MostLost) strcpy(failed[failedCount++],step);
            }
            unsigned i=0;
            while (i<count && strcmp(runs[i],run)) ++i;
            if (i==count) {
                if (count==MostRuns) continue;
                strcpy(runs[count++],run);
            }
            snprintf(last[i],sizeof(last[i]),"%c %s",kind,step);
        }
        fclose(f);
        for (unsigned i=0;i<count;i++) {
            if (!strcmp(runs[i],runId) || last[i][0]!='B' || !last[i][2]) continue;
            unsigned k=0;
            while (k<lostCount && strcmp(lost[k],last[i]+2)) ++k;
            if (k==lostCount && lostCount<MostLost) strcpy(lost[lostCount++],last[i]+2);
        }
    }
    stepsFd=open(path,O_WRONLY|O_APPEND|O_CREAT,0644);
}
static int was(const char *format,...) __attribute__((format(printf,1,2)));
static int was(const char *format,...) {
    char name[72];
    va_list ap;
    va_start(ap,format);
    vsnprintf(name,sizeof(name),format,ap);
    va_end(ap);
    for (unsigned i=0;i<lostCount;i++) if (!strcmp(lost[i],name)) return 1;
    return 0;
}
static void stepLine(char kind,const char *step,int code) {
    char line[160];
    // The last field: milliseconds since the machine started.
    const unsigned long long ms=clock_gettime_nsec_np(CLOCK_UPTIME_RAW)/1000000ull;
    const int n=kind=='B' ? snprintf(line,sizeof(line),"B %s %s 0 %llu\n",runId,step,ms):
                kind=='E' ? snprintf(line,sizeof(line),"E %s %s %d %llu\n",runId,step,code,ms):
                            snprintf(line,sizeof(line),"F %s - 0 %llu\n",runId,ms);
    if (stepsFd<0 || n<=0 || write(stepsFd,line,(size_t)n)!=n) return;
    durable(stepsFd);
}
static void stepBegin(const char *format,...) __attribute__((format(printf,1,2)));
static void stepBegin(const char *format,...) {
    va_list ap;
    va_start(ap,format);
    vsnprintf(stepNow,sizeof(stepNow),format,ap);
    va_end(ap);
    for (char *c=stepNow;*c;c++) if (*c==' ' || *c=='\n') *c='_';
    if (trail) say("> %s",stepNow);
    stepLine('B',stepNow,0);
}
static void stepEnd(int code) {stepLine('E',stepNow,code);}
static int failedBefore(const char *part) {
    char name[72];
    snprintf(name,sizeof(name),"part:%s",part);
    for (unsigned i=0;i<failedCount;i++) if (!strcmp(failed[i],name)) return 1;
    return 0;
}
static void stopped(int sig) {
    void *frames[40];
    const int n=backtrace(frames,40);
    if (trail) {
        fprintf(trail,"SIGNAL %d\n",sig);
        fflush(trail);
        backtrace_symbols_fd(frames,n,fileno(trail));
        fsync(fileno(trail));
    }
    _exit(128+sig);
}

// ---- raw: the interface of NativeAdrenoABI.h, by its numbers ----
enum { Query=1, BoAlloc=2, BoMap=3, BoFree=4, Submit=5, WaitFence=6, GetStatus=8, BoCpuMap=13, BoCpuUnmap=14, DeviceInfo=15 };
static io_connect_t port;
static kern_return_t kcall(uint32_t method,const void *in,size_t inBytes,void *out,size_t outBytes) {
    uint8_t record[8+3200];
    const uint32_t head[2]={0x4e544e4cu,method};
    if (inBytes>3200) return kIOReturnBadArgument;
    memcpy(record,head,8);
    if (inBytes) memcpy(record+8,in,inBytes);
    size_t got=outBytes;
    return IOConnectCallStructMethod(port,0,record,8+inBytes,outBytes ? out:NULL,outBytes ? &got:NULL);
}
static unsigned odd(unsigned v) {v^=v>>16;v^=v>>8;v^=v>>4;return (0x9669u>>(v&15))&1;}
static unsigned pkt7(unsigned op,unsigned n) {return 0x70000000u|(odd(op)<<23)|(op<<16)|(odd(n)<<15)|n;}
struct RawBuffer { uint64_t handle,iova,bytes; uint32_t *words; uint32_t token; };
// A buffer in three steps, so that each has its own line in the steps file:
// the memory, the CPU's view of it, and its place in the GPU's window.
static int rawAlloc(struct RawBuffer *b,uint64_t bytes) {
    uint64_t alloc[2]={bytes,12},handle=0;
    kern_return_t rc=kcall(BoAlloc,alloc,16,&handle,8);
    say("alloc bytes=%llu rc=%x handle=%llu",bytes,rc,handle);
    if (rc || !handle) return 1;
    *b=(struct RawBuffer){handle,0,bytes,NULL,0};
    return 0;
}
static int rawView(struct RawBuffer *b) {
    struct { uint32_t token,reserved; uint64_t bytes; } view={0};
    kern_return_t rc=kcall(BoCpuMap,&b->handle,8,&view,16);
    say("cpumap rc=%x token=%u bytes=%llu",rc,view.token,view.bytes);
    if (rc || view.bytes<b->bytes) return 1;
    mach_vm_address_t address=0;
    mach_vm_size_t length=0;
    rc=IOConnectMapMemory64(port,view.token,mach_task_self(),&address,&length,kIOMapAnywhere|kIOMapWriteCombineCache);
    say("view rc=%x length=%llu",rc,(unsigned long long)length);
    if (rc || !address || length<b->bytes) return 1;
    b->words=(uint32_t *)(uintptr_t)address;b->token=view.token;
    return 0;
}
static int rawMap(struct RawBuffer *b,uint64_t iova,unsigned permissions) {
    struct { uint64_t handle,iova; uint32_t permissions,writeback,shareability,reserved; } map={b->handle,iova,permissions,0,2,0};
    uint64_t at=0;
    kern_return_t rc=kcall(BoMap,&map,32,&at,8);
    say("map iova=%llx permissions=%u rc=%x at=%llx",iova,permissions,rc,at);
    if (rc || at!=iova) return 1;
    b->iova=iova;
    return 0;
}
// rc7, beside the interface: {1, stage} of the opening, {2, parts} of a frame.
static kern_return_t rawStage(unsigned what,unsigned value) {
    const uint32_t q[2]={what,value};
    const kern_return_t rc=kcall(0x1001,q,8,NULL,0);
    say("%s %u rc=%x",what==1 ? "stage":what==2 ? "parts":"borrow",value,rc);
    return rc;
}
// rc14, {3, mode}: how the kernel offers the caller's own pages as buffers
// from here on. Asked on a connection of its own, before the driver's.
static int borrowChoose(unsigned mode) {
    const char *name=getenv("TU_DARWIN_SERVICE");
    io_service_t service=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching(name && *name ? name:"IOAccelerator"));
    if (!service) return 1;
    io_connect_t c=0;
    kern_return_t rc=IOServiceOpen(service,mach_task_self(),0x4147,&c);
    IOObjectRelease(service);
    if (rc) {say("open rc=%x",rc);return 1;}
    port=c;
    const uint32_t q[2]={3,mode};
    rc=kcall(0x1001,q,8,NULL,0);
    uint32_t params[6]={0};
    const kern_return_t asked=kcall(Query,NULL,0,params,24);
    port=0;
    IOServiceClose(c);
    say("borrow %u rc=%x query rc=%x flags=%x",mode,rc,asked,params[3]);
    return rc!=0;
}
static int rawSubmit(const struct RawBuffer *b,unsigned words,uint64_t *fence) {
    struct { uint32_t count,reserved; uint64_t queue,waitFence,waitTimeout; uint64_t handle,iova,bytes; } s={1,0,0,0,0,b->handle,b->iova,words*4ull};
    *fence=0;
    const uint64_t begin=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    kern_return_t rc=kcall(Submit,&s,sizeof(s),fence,8);
    say("submit words=%u rc=%x fence=%llu us=%llu",words,rc,*fence,(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)-begin)/1000);
    if (rc || !*fence) return 1;
    uint64_t wait[2]={*fence,0};
    rc=kcall(WaitFence,wait,16,NULL,0);
    say("wait rc=%x",rc);
    return rc!=0;
}
// The kernel serves one client. The process before this one may still be on
// its way out: wait until the place is free, then give it back for the driver.
static int placeFree(void) {
    const char *name=getenv("TU_DARWIN_SERVICE");
    for (unsigned i=0;i<50;i++) {
        io_service_t service=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching(name && *name ? name:"IOAccelerator"));
        if (!service) {say("service missing");return 1;}
        io_connect_t c=0;
        const kern_return_t rc=IOServiceOpen(service,mach_task_self(),0x4147,&c);
        IOObjectRelease(service);
        if (!rc) {
            // 5: the display's GPU service has closed, after a failure of its
            // own or of an earlier part. Nothing of the route works then.
            uint64_t status[2]={1,1};
            port=c;
            const kern_return_t asked=kcall(GetStatus,NULL,0,status,16);
            port=0;
            IOServiceClose(c);
            say("place free after %u waits, status rc=%x faults=%llu",i,asked,status[0]);
            return asked || status[0] ? 5:0;
        }
        if (rc==(kern_return_t)0xe00002d8) {say("open rc=%x: the service is not ready",rc);return 5;}
        if (rc!=kIOReturnBusy) {say("open rc=%x",rc);return 1;}
        usleep(100000);
    }
    say("the place stayed taken");
    return 1;
}
// One word written by the GPU into the second buffer, and its neighbours kept.
static int rawWrite(struct RawBuffer *commands,struct RawBuffer *target,uint32_t value) {
    uint64_t fence=0;
    commands->words[0]=pkt7(0x3d,3);
    commands->words[1]=(uint32_t)(target->iova+256);commands->words[2]=(uint32_t)((target->iova+256)>>32);
    commands->words[3]=value;
    __asm__ volatile("dsb sy":::"memory");
    if (rawSubmit(commands,4,&fence)) return 1;
    const uint32_t seen=target->words[64],left=target->words[63],right=target->words[65];
    if (seen==value && left==0xa500003f && right==0xa5000041) return 0;
    say("written word %08x for %08x, neighbours %08x %08x",seen,value,left,right);
    return 1;
}
#define STEP(CODE,...) do { stepBegin(__VA_ARGS__); const int code_=(CODE); stepEnd(code_); if (code_) {say("FAIL %s",stepNow);return 1;} } while (0)
static const char *const needed[]={"connect-once","connect","probe","query","device","alloc","view","memory","stage:1","stage:2","map",
                                   "frame:0","frame:+1","write"};
static int raw(void) {
    // Without these nothing of the route can be tried. One that ended an
    // earlier run with the machine is not taken again.
    for (unsigned i=0;i<sizeof(needed)/sizeof(needed[0]);i++)
        if (was("%s",needed[i])) {say("STOP %s reset the machine in an earlier run and cannot be left out",needed[i]);return 3;}
    stepBegin("connect-once");
    const int place=placeFree();
    stepEnd(place);
    if (place==5) {say("STOP the GPU service is closed");return 5;}
    if (place) {say("FAIL connect-once");return 1;}
    const char *name=getenv("TU_DARWIN_SERVICE");
    io_service_t service=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching(name && *name ? name:"IOAccelerator"));
    say("service %s",service ? "found":"missing");
    if (!service) return 1;
    kern_return_t rc=0;
    stepBegin("connect");
    rc=IOServiceOpen(service,mach_task_self(),0x4147,&port);
    stepEnd((int)rc);
    IOObjectRelease(service);
    say("open rc=%x",rc);
    if (rc) return 1;
    const uint32_t probe[2]={0x4e544e4cu,0xffffffffu};
    stepBegin("probe");
    rc=IOConnectCallStructMethod(port,0,probe,8,NULL,NULL);
    stepEnd((int)rc);
    say("probe rc=%x",rc);
    if (rc) return 1;
    struct { uint32_t abi,in,out,flags; uint64_t most; } params={0};
    stepBegin("query");
    rc=kcall(Query,NULL,0,&params,24);
    stepEnd((int)rc);
    say("query rc=%x abi=%u bits=%u/%u flags=%x most=%llu",rc,params.abi,params.in,params.out,params.flags,params.most);
    if (rc || params.abi!=2) return 1;
    struct { uint32_t chip,gmem; uint64_t gmemBase,trap,start,size; uint32_t hbb,swizzle,macrotile,ubwc,flags,reserved; } info={0};
    stepBegin("device");
    rc=kcall(DeviceInfo,NULL,0,&info,64);
    stepEnd((int)rc);
    say("device rc=%x chip=%x gmem=%u window=%llx+%llx flags=%x",rc,info.chip,info.gmem,info.start,info.size,info.flags);
    if (rc || !info.size) return 1;
    // PASS 1: memory of the client, seen by the CPU. Nothing of the GPU yet.
    struct RawBuffer commands,target;
    STEP(rawAlloc(&commands,16384) || rawAlloc(&target,16384),"alloc");
    STEP(rawView(&commands) || rawView(&target),"view");
    stepBegin("memory");
    for (unsigned i=0;i<4096;i++) {commands.words[i]=0;target.words[i]=0xa5000000u+i;}
    __asm__ volatile("dsb sy":::"memory");
    unsigned wrong=0;
    for (unsigned i=0;i<4096;i++) wrong+=target.words[i]!=0xa5000000u+i;
    stepEnd((int)wrong);
    say("%s memory: %u of 4096 words differ",wrong ? "FAIL":"PASS",wrong);
    if (wrong) return 1;
    // PASS 2: the window. Its tables are memory only; the link is the first
    // thing the GPU's address space sees.
    STEP(rawStage(1,1),"stage:1");
    STEP(rawStage(1,2),"stage:2");
    STEP(rawMap(&commands,info.start+0x100000,1) || rawMap(&target,info.start+0x200000,3),"map");
    say("PASS window linked, two buffers mapped");
    // PASS 3: frames. The first has only what the display's own jobs use;
    // then one part more at a time: the client's commands (1), the kernel's
    // closing commands (2), the flush of the GPU's caches (4), the reset of
    // the context (8). A part that reset the machine before stays out.
    uint64_t fence=0;
    unsigned parts=0;
    commands.words[0]=pkt7(0x10,3);
    __asm__ volatile("dsb sy":::"memory");
    STEP(rawStage(2,0) || rawSubmit(&commands,4,&fence),"frame:0");
    for (unsigned bit=1;bit<=8;bit<<=1) {
        if (was("frame:+%u",bit)) {say("LEFT OUT frame part %u: it reset the machine in an earlier run",bit);continue;}
        STEP(rawStage(2,parts|bit) || rawSubmit(&commands,4,&fence),"frame:+%u",bit);
        parts|=bit;
    }
    say("PASS frames, parts %u of 15, fence %llu",parts,fence);
    // PASS 4: the GPU writes one word of the second buffer (CP_MEM_WRITE).
    STEP(rawWrite(&commands,&target,0x1badcafe),"write");
    say("PASS memory write: word %08x, neighbours %08x %08x",target.words[64],target.words[63],target.words[65]);
    // PASS 5: the registers a general client needs, a group at a time, and a
    // write after each. A group that reset the machine before stays out. Not
    // here: stage 7 (skipped), and protection, which has a part of its own.
    unsigned stages=6;
    for (unsigned which=3;which<=6;which++) {
        if (was("stage:%u",which) || was("after:%u",which)) {
            say("LEFT OUT stage %u: it reset the machine in an earlier run",which);
            continue;
        }
        STEP(rawStage(1,which),"stage:%u",which);
        STEP(rawWrite(&commands,&target,0x33000000u+which),"after:%u",which);
        stages|=1u<<which;
    }
    say("PASS register groups, stages %x of 7e",stages);
    // PASS 6: the same write 64 times, each with its own value.
    stepBegin("repeat");
    for (unsigned i=0;i<64;i++)
        if (rawWrite(&commands,&target,0x51000000u+i)) {stepEnd(1);say("FAIL repeat %u: %08x",i,target.words[64]);return 1;}
    stepEnd(0);
    say("PASS 64 more writes");
    uint64_t status[2]={1,1};
    rc=kcall(GetStatus,NULL,0,status,16);
    say("status rc=%x faults=%llu",rc,status[0]);
    stepBegin("release");
    for (struct RawBuffer *b=&commands;b;b=b==&commands ? &target:NULL) {
        IOConnectUnmapMemory64(port,b->token,mach_task_self(),(mach_vm_address_t)(uintptr_t)b->words);
        uint64_t unmap[2]={b->handle,b->token};
        kcall(BoCpuUnmap,unmap,16,NULL,0);
        rc=kcall(BoFree,&b->handle,8,NULL,0);
        say("free rc=%x",rc);
        if (rc) {stepEnd(1);return 1;}
    }
    IOServiceClose(port);
    stepEnd(0);
    say("RESULT parts=%u stages=%x",parts,stages);
    say(status[0] ? "FAIL the service reports a fault":"PASS raw");
    return status[0]!=0;
}

// ---- stages on their own: a part that takes kernel stages FIRST to LAST
// while the window is open, with a write by the GPU after each and REPEATS
// more at the end. "protect" is stages 8 and 9 (8 names the protected ranges
// and changes nothing by itself, 9 switches protection on); "layout" is stage
// 10 and "ccu" stage 11.
// rc14. Borrowed pages by themselves, without the driver: this program lends
// the kernel a block of its own memory and the GPU works on single words of
// it. In each round the CPU reads and changes a word, so that its caches hold
// the line, and the GPU then writes that word (CP_MEM_WRITE): the CPU must
// read the GPU's value. Then the CPU changes another word and the GPU copies
// it into a buffer of the kernel's (CP_MEM_TO_MEM): the copy must be the CPU's
// value. Three ways: 1 the kernel cleans the caches around each submission,
// 2 the pages are mapped through the caches, 3 neither. The third is the
// control: there the answers are expected to be wrong, which shows that the
// check can fail.
enum { BoImport=16, LentBytes=262144, LentRounds=64 };
static int lentPart(void) {
    if (was("lent:connect") || was("lent:buffers")) {say("STOP the lent part reset the machine outside its three ways");return 3;}
    stepBegin("lent:connect");
    const int place=placeFree();
    stepEnd(place);
    if (place==5) {say("STOP the GPU service is closed");return 5;}
    if (place) return 1;
    const char *name=getenv("TU_DARWIN_SERVICE");
    io_service_t service=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching(name && *name ? name:"IOAccelerator"));
    if (!service) return 1;
    kern_return_t rc=IOServiceOpen(service,mach_task_self(),0x4147,&port);
    IOObjectRelease(service);
    say("open rc=%x",rc);
    if (rc) return 1;
    struct { uint32_t chip,gmem; uint64_t gmemBase,trap,start,size; uint32_t hbb,swizzle,macrotile,ubwc,flags,reserved; } info={0};
    rc=kcall(DeviceInfo,NULL,0,&info,64);
    say("device rc=%x",rc);
    if (rc || !info.size) return 1;
    struct RawBuffer commands,target;
    STEP(rawAlloc(&commands,16384) || rawAlloc(&target,16384) || rawView(&commands) || rawView(&target) ||
         rawMap(&commands,info.start+0x100000,1) || rawMap(&target,info.start+0x200000,3),"lent:buffers");
    mach_vm_address_t mine=0;
    if (mach_vm_allocate(mach_task_self(),&mine,LentBytes,VM_FLAGS_ANYWHERE)) {say("FAIL no memory to lend");return 1;}
    volatile uint32_t *words=(volatile uint32_t *)(uintptr_t)mine;
    int failed=0;
    for (unsigned mode=1;mode<=3;mode++) {
        if (was("lent:choose:%u",mode) || was("lent:import:%u",mode) || was("lent:map:%u",mode) || was("lent:rounds:%u",mode) ||
            was("lent:free:%u",mode)) {
            say("LEFT OUT way %u: it reset the machine in an earlier run",mode);
            continue;
        }
        for (unsigned i=0;i<LentBytes/4;i++) words[i]=0x10000000u+i;
        for (unsigned i=0;i<4096;i++) target.words[i]=0xa5000000u+i;
        __asm__ volatile("dsb sy":::"memory");
        stepBegin("lent:choose:%u",mode);
        rc=rawStage(3,mode);
        stepEnd(rc!=0);
        if (rc) {say("FAIL way %u is not offered",mode);failed=1;continue;}
        const uint64_t lend[2]={mine,LentBytes};
        uint64_t handle=0;
        stepBegin("lent:import:%u",mode);
        rc=kcall(BoImport,lend,16,&handle,8);
        say("import rc=%x handle=%llu",rc,handle);
        stepEnd(rc || !handle);
        if (rc || !handle) {say("FAIL way %u: the kernel did not take the pages",mode);failed=1;continue;}
        struct RawBuffer lent={handle,0,LentBytes,(uint32_t *)(uintptr_t)mine,0};
        stepBegin("lent:map:%u",mode);
        const int mapped=rawMap(&lent,info.start+0x400000,3);
        stepEnd(mapped);
        unsigned toCpu=0,toGpu=0,submits=0,firstCpu=0,firstGpu=0;
        if (!mapped) {
            stepBegin("lent:rounds:%u",mode);
            int broken=0;
            for (unsigned i=0;i<LentRounds && !broken;i++) {
                // Each round in a page of its own; the two words in different lines of it.
                const unsigned a=i*1008,b=a+256;
                uint64_t fence=0;
                const uint32_t gpuValue=0x6b000000u+mode*0x10000u+i,cpuValue=0x7c000000u+mode*0x10000u+i;
                (void)words[a];
                words[a]=0x5a000000u+i;
                commands.words[0]=pkt7(0x3d,3);
                commands.words[1]=(uint32_t)(lent.iova+4*a);commands.words[2]=(uint32_t)((lent.iova+4*a)>>32);
                commands.words[3]=gpuValue;
                __asm__ volatile("dsb sy":::"memory");
                if (rawSubmit(&commands,4,&fence)) {broken=1;break;}
                const uint32_t seen=words[a];
                if (seen!=gpuValue && !toCpu++) firstCpu=seen;
                words[b]=cpuValue;
                target.words[32+i]=0xa5a5a5a5u;
                commands.words[0]=pkt7(0x73,5);
                commands.words[1]=0;
                commands.words[2]=(uint32_t)(target.iova+4*(32+i));commands.words[3]=(uint32_t)((target.iova+4*(32+i))>>32);
                commands.words[4]=(uint32_t)(lent.iova+4*b);commands.words[5]=(uint32_t)((lent.iova+4*b)>>32);
                __asm__ volatile("dsb sy":::"memory");
                if (rawSubmit(&commands,6,&fence)) {broken=1;break;}
                const uint32_t got=target.words[32+i];
                if (got!=cpuValue && !toGpu++) firstGpu=got;
                submits+=2;
            }
            stepEnd(broken);
            if (broken) {say("FAIL way %u: a submission failed",mode);failed=1;}
        } else {say("FAIL way %u: the pages were not mapped",mode);failed=1;}
        stepBegin("lent:free:%u",mode);
        rc=kcall(BoFree,&handle,8,NULL,0);
        stepEnd(rc!=0);
        if (rc) {say("FAIL way %u: the pages were not given back (%x)",mode,rc);failed=1;break;}
        // What the block holds once it is this program's alone again.
        unsigned later=0;
        for (unsigned i=0;i<LentRounds;i++) later+=words[i*1008]!=0x6b000000u+mode*0x10000u+i;
        if (!mapped) say("RESULT lent way=%u rounds=%u gpu-to-cpu-wrong=%u first=%08x cpu-to-gpu-wrong=%u first=%08x afterwards-wrong=%u",
                         mode,submits/2,toCpu,firstCpu,toGpu,firstGpu,later);
    }
    rc=rawStage(3,0);
    uint64_t status[2]={1,1};
    const kern_return_t asked=kcall(GetStatus,NULL,0,status,16);
    say("status rc=%x faults=%llu",asked,status[0]);
    for (struct RawBuffer *b=&commands;b;b=b==&commands ? &target:NULL) {
        IOConnectUnmapMemory64(port,b->token,mach_task_self(),(mach_vm_address_t)(uintptr_t)b->words);
        uint64_t unmap[2]={b->handle,b->token};
        kcall(BoCpuUnmap,unmap,16,NULL,0);
        kcall(BoFree,&b->handle,8,NULL,0);
    }
    IOServiceClose(port);
    mach_vm_deallocate(mach_task_self(),mine,LentBytes);
    if (asked || status[0]) {say("FAIL the service reports a fault");return 1;}
    say("%s lent",failed || rc ? "FAIL":"PASS");
    return failed || rc ? 1:0;
}
// rc10: FRAMES is which parts the kernel's frames have from here on ("keep"
// and "restore" change only that, with FIRST above LAST).
static int stagePart(const char *part,unsigned first,unsigned last,unsigned repeats,unsigned frames) {
    if (was("%s:connect",part) || was("%s:buffers",part) || was("%s:before",part) || was("%s:repeat",part)) {
        say("STOP the %s part reset the machine outside its stages",part);
        return 3;
    }
    stepBegin("%s:connect",part);
    const int place=placeFree();
    stepEnd(place);
    if (place==5) {say("STOP the GPU service is closed");return 5;}
    if (place) return 1;
    const char *name=getenv("TU_DARWIN_SERVICE");
    io_service_t service=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching(name && *name ? name:"IOAccelerator"));
    if (!service) return 1;
    kern_return_t rc=IOServiceOpen(service,mach_task_self(),0x4147,&port);
    IOObjectRelease(service);
    say("open rc=%x",rc);
    if (rc) return 1;
    struct { uint32_t chip,gmem; uint64_t gmemBase,trap,start,size; uint32_t hbb,swizzle,macrotile,ubwc,flags,reserved; } info={0};
    rc=kcall(DeviceInfo,NULL,0,&info,64);
    say("device rc=%x hbb=%u swizzle=%u macrotile=%u ubwc=%u",rc,info.hbb,info.swizzle,info.macrotile,info.ubwc);
    if (rc || !info.size) return 1;
    struct RawBuffer commands,target;
    // The window is open already: the raw part and the scenes used it.
    STEP(rawAlloc(&commands,16384) || rawAlloc(&target,16384) || rawView(&commands) || rawView(&target) ||
         rawMap(&commands,info.start+0x100000,1) || rawMap(&target,info.start+0x200000,3),"%s:buffers",part);
    for (unsigned i=0;i<4096;i++) {commands.words[i]=0;target.words[i]=0xa5000000u+i;}
    __asm__ volatile("dsb sy":::"memory");
    STEP(rawStage(2,frames) || rawWrite(&commands,&target,0x1badcafe),"%s:before",part);
    unsigned stages=0,wanted=0;
    for (unsigned which=first;which<=last;which++) {
        wanted|=1u<<which;
        if (was("stage:%u",which) || was("after:%u",which)) {
            say("LEFT OUT stage %u: it reset the machine in an earlier run",which);
            continue;
        }
        STEP(rawStage(1,which),"stage:%u",which);
        STEP(rawWrite(&commands,&target,0x33000000u+which),"after:%u",which);
        stages|=1u<<which;
    }
    stepBegin("%s:repeat",part);
    for (unsigned i=0;i<repeats;i++)
        if (rawWrite(&commands,&target,0x52000000u+i)) {stepEnd(1);say("FAIL repeat %u: %08x",i,target.words[64]);return 1;}
    stepEnd(0);
    uint64_t status[2]={1,1};
    rc=kcall(GetStatus,NULL,0,status,16);
    say("status rc=%x faults=%llu",rc,status[0]);
    for (struct RawBuffer *b=&commands;b;b=b==&commands ? &target:NULL) {
        IOConnectUnmapMemory64(port,b->token,mach_task_self(),(mach_vm_address_t)(uintptr_t)b->words);
        uint64_t unmap[2]={b->handle,b->token};
        kcall(BoCpuUnmap,unmap,16,NULL,0);
        kcall(BoFree,&b->handle,8,NULL,0);
    }
    IOServiceClose(port);
    say("RESULT %s stages=%x frames=%u",part,stages,frames);
    if (status[0]) say("FAIL the service reports a fault");
    else say(stages==wanted ? "PASS %s":"PASS %s, in part",part);
    return status[0]!=0;
}

// ---- scenes: Vulkan, for either renderer ----
#define CHECK(X) do { VkResult r_=(X); if (r_!=VK_SUCCESS) { say("FAIL %s = %d (line %d)",#X,r_,__LINE__); return 1; } } while (0)
static PFN_vkGetInstanceProcAddr gipa;
static VkInstance instance;
static VkDevice device;
static VkPhysicalDevice gpu;
static PFN_vkGetDeviceProcAddr gdpa;
#define I(NAME) ((PFN_##NAME)gipa(instance,#NAME))
#define D(NAME) ((PFN_##NAME)gdpa(device,#NAME))
struct Draw { float rect[4],size[2]; int32_t origin[2]; float color[4]; };
static const struct { uint32_t w,h; } targets[2]={{256,256},{1280,800}};
enum { Scenes=5, TexSide=64, Repeats=8 };

static uint32_t memoryType(uint32_t bits,VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties m;
    I(vkGetPhysicalDeviceMemoryProperties)(gpu,&m);
    for (uint32_t i=0;i<m.memoryTypeCount;i++)
        if ((bits&(1u<<i)) && (m.memoryTypes[i].propertyFlags&want)==want) return i;
    return UINT32_MAX;
}
static int makeImage(uint32_t w,uint32_t h,VkImageUsageFlags usage,VkImage *image,VkImageView *view) {
    VkImageCreateInfo ci={.sType=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,.imageType=VK_IMAGE_TYPE_2D,
        .format=VK_FORMAT_B8G8R8A8_UNORM,.extent={w,h,1},.mipLevels=1,.arrayLayers=1,
        .samples=VK_SAMPLE_COUNT_1_BIT,.tiling=VK_IMAGE_TILING_OPTIMAL,.usage=usage};
    CHECK(D(vkCreateImage)(device,&ci,NULL,image));
    VkMemoryRequirements req;
    D(vkGetImageMemoryRequirements)(device,*image,&req);
    VkMemoryAllocateInfo ai={.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,.allocationSize=req.size,
        .memoryTypeIndex=memoryType(req.memoryTypeBits,0)};
    VkDeviceMemory memory;
    CHECK(D(vkAllocateMemory)(device,&ai,NULL,&memory));
    CHECK(D(vkBindImageMemory)(device,*image,memory,0));
    VkImageViewCreateInfo vi={.sType=VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,.image=*image,
        .viewType=VK_IMAGE_VIEW_TYPE_2D,.format=ci.format,.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
    CHECK(D(vkCreateImageView)(device,&vi,NULL,view));
    return 0;
}
static int makeBuffer(VkDeviceSize bytes,VkBufferUsageFlags usage,VkBuffer *buffer,void **mapped) {
    VkBufferCreateInfo ci={.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,.size=bytes,.usage=usage};
    CHECK(D(vkCreateBuffer)(device,&ci,NULL,buffer));
    VkMemoryRequirements req;
    D(vkGetBufferMemoryRequirements)(device,*buffer,&req);
    VkMemoryAllocateInfo ai={.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,.allocationSize=req.size,
        .memoryTypeIndex=memoryType(req.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
    if (ai.memoryTypeIndex==UINT32_MAX) {say("FAIL no host memory type");return 1;}
    VkDeviceMemory memory;
    CHECK(D(vkAllocateMemory)(device,&ai,NULL,&memory));
    CHECK(D(vkBindBufferMemory)(device,*buffer,memory,0));
    CHECK(D(vkMapMemory)(device,memory,0,VK_WHOLE_SIZE,0,mapped));
    return 0;
}
// A texel pattern with no two neighbours alike. Alpha is 255 or 128.
static uint32_t texel(unsigned x,unsigned y) {
    const unsigned r=(x*4+y)&255,g=(y*4+x*2)&255,b=(x*y+17)&255,a=(x/8+y/8)&1 ? 255:128;
    // Premultiplied, so that source-over needs no further product.
    return a<<24|(r*a/255)<<16|(g*a/255)<<8|(b*a/255);
}
static int scenes(const char *driver,const char *directory,const char *label) {
    void *lib=dlopen(driver,RTLD_NOW);
    if (!lib) {say("FAIL dlopen: %s",dlerror());return 1;}
    gipa=(PFN_vkGetInstanceProcAddr)dlsym(lib,"vk_icdGetInstanceProcAddr");
    if (!gipa) {say("FAIL no entry point");return 1;}
    say("driver loaded");
    const int again=strcmp(label,"cpu")!=0;
    const char *how=getenv("SURFACE_NATIVE_SYNC");
    const int sync=how && *how ? atoi(how):1;
    say("sync %d",sync);
    if (was("setup:%s",label)) {say("STOP setting up %s reset the machine in an earlier run",label);return 3;}
    stepBegin("setup:%s",label);
    VkApplicationInfo app={.sType=VK_STRUCTURE_TYPE_APPLICATION_INFO,.apiVersion=VK_API_VERSION_1_1};
    VkInstanceCreateInfo ici={.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,.pApplicationInfo=&app};
    CHECK(((PFN_vkCreateInstance)gipa(NULL,"vkCreateInstance"))(&ici,NULL,&instance));
    uint32_t count=1;
    VkResult found=I(vkEnumeratePhysicalDevices)(instance,&count,&gpu);
    if ((found!=VK_SUCCESS && found!=VK_INCOMPLETE) || !count) {say("FAIL no device (%d)",found);return 1;}
    VkPhysicalDeviceProperties props;
    I(vkGetPhysicalDeviceProperties)(gpu,&props);
    say("device \"%s\" id=%x api=%u.%u.%u",props.deviceName,props.deviceID,VK_VERSION_MAJOR(props.apiVersion),
        VK_VERSION_MINOR(props.apiVersion),VK_VERSION_PATCH(props.apiVersion));
    float priority=1;
    VkDeviceQueueCreateInfo qci={.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,.queueCount=1,.pQueuePriorities=&priority};
    VkDeviceCreateInfo dci={.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,.queueCreateInfoCount=1,.pQueueCreateInfos=&qci};
    CHECK(I(vkCreateDevice)(gpu,&dci,NULL,&device));
    gdpa=I(vkGetDeviceProcAddr);
    VkQueue queue;
    D(vkGetDeviceQueue)(device,0,0,&queue);
    say("device created");

    VkAttachmentDescription color={.format=VK_FORMAT_B8G8R8A8_UNORM,.samples=VK_SAMPLE_COUNT_1_BIT,
        .loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR,.storeOp=VK_ATTACHMENT_STORE_OP_STORE,
        .stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE,.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .initialLayout=VK_IMAGE_LAYOUT_UNDEFINED,.finalLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL};
    VkAttachmentReference ref={0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass={.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS,.colorAttachmentCount=1,.pColorAttachments=&ref};
    // What comes after the pass reads what it wrote: a copy out of the target,
    // or the fragment shader of the next pass. Sync 1 says so here; 2 says it
    // with a barrier after the pass; 0 does not say it (rc8 to rc10).
    VkSubpassDependency leaving={.srcSubpass=0,.dstSubpass=VK_SUBPASS_EXTERNAL,
        .srcStageMask=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,.dstStageMask=VK_PIPELINE_STAGE_TRANSFER_BIT,
        .srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT};
    VkRenderPassCreateInfo rci={.sType=VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,.attachmentCount=1,
        .pAttachments=&color,.subpassCount=1,.pSubpasses=&subpass,.dependencyCount=sync==1,.pDependencies=&leaving};
    VkRenderPass pass,passMid;
    CHECK(D(vkCreateRenderPass)(device,&rci,NULL,&pass));
    // The same pass for an image that the next pass samples.
    color.finalLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    leaving.dstStageMask=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;leaving.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
    CHECK(D(vkCreateRenderPass)(device,&rci,NULL,&passMid));

    VkImage texture;
    VkImageView textureView;
    if (makeImage(TexSide,TexSide,VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT,&texture,&textureView)) return 1;
    VkBuffer staging;
    void *stagingWords;
    if (makeBuffer(TexSide*TexSide*4,VK_BUFFER_USAGE_TRANSFER_SRC_BIT,&staging,&stagingWords)) return 1;
    for (unsigned y=0;y<TexSide;y++) for (unsigned x=0;x<TexSide;x++) ((uint32_t *)stagingWords)[y*TexSide+x]=texel(x,y);

    VkSamplerCreateInfo sci={.sType=VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,.magFilter=VK_FILTER_NEAREST,.minFilter=VK_FILTER_NEAREST,
        .addressModeU=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,.addressModeV=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE};
    VkSampler sampler;
    CHECK(D(vkCreateSampler)(device,&sci,NULL,&sampler));
    VkDescriptorSetLayoutBinding binding={.binding=0,.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .descriptorCount=1,.stageFlags=VK_SHADER_STAGE_FRAGMENT_BIT};
    VkDescriptorSetLayoutCreateInfo lci={.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,.bindingCount=1,.pBindings=&binding};
    VkDescriptorSetLayout setLayout;
    CHECK(D(vkCreateDescriptorSetLayout)(device,&lci,NULL,&setLayout));
    VkPushConstantRange range={VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(struct Draw)};
    VkPipelineLayoutCreateInfo plci={.sType=VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,.setLayoutCount=1,.pSetLayouts=&setLayout,
        .pushConstantRangeCount=1,.pPushConstantRanges=&range};
    VkPipelineLayout layout;
    CHECK(D(vkCreatePipelineLayout)(device,&plci,NULL,&layout));
    VkDescriptorPoolSize size={VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,3};
    VkDescriptorPoolCreateInfo pci={.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,.maxSets=3,.poolSizeCount=1,.pPoolSizes=&size};
    VkDescriptorPool pool;
    CHECK(D(vkCreateDescriptorPool)(device,&pci,NULL,&pool));
    VkDescriptorSetAllocateInfo dai={.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,.descriptorPool=pool,
        .descriptorSetCount=1,.pSetLayouts=&setLayout};
    VkDescriptorSet set;
    CHECK(D(vkAllocateDescriptorSets)(device,&dai,&set));
    VkDescriptorImageInfo info={sampler,textureView,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet write={.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,.dstSet=set,.descriptorCount=1,
        .descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,.pImageInfo=&info};
    D(vkUpdateDescriptorSets)(device,1,&write,0,NULL);

    // Opaque colour, opaque texels, and texels over what is there.
    VkShaderModuleCreateInfo mci[3]={
        {.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,.codeSize=sizeof(spv_rect),.pCode=spv_rect},
        {.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,.codeSize=sizeof(spv_flat),.pCode=spv_flat},
        {.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,.codeSize=sizeof(spv_texel),.pCode=spv_texel}};
    VkShaderModule modules[3];
    for (int i=0;i<3;i++) CHECK(D(vkCreateShaderModule)(device,&mci[i],NULL,&modules[i]));
    VkPipeline pipelines[3];
    for (int kind=0;kind<3;kind++) {
        VkPipelineShaderStageCreateInfo stages[2]={
            {.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,.stage=VK_SHADER_STAGE_VERTEX_BIT,.module=modules[0],.pName="main"},
            {.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,.stage=VK_SHADER_STAGE_FRAGMENT_BIT,
             .module=modules[kind ? 2:1],.pName="main"}};
        VkPipelineVertexInputStateCreateInfo vin={.sType=VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia={.sType=VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
            .topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP};
        VkPipelineViewportStateCreateInfo vps={.sType=VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,.viewportCount=1,.scissorCount=1};
        VkPipelineRasterizationStateCreateInfo rs={.sType=VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
            .polygonMode=VK_POLYGON_MODE_FILL,.cullMode=VK_CULL_MODE_NONE,.lineWidth=1};
        VkPipelineMultisampleStateCreateInfo ms={.sType=VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
            .rasterizationSamples=VK_SAMPLE_COUNT_1_BIT};
        VkPipelineColorBlendAttachmentState att={.blendEnable=kind==2,
            .srcColorBlendFactor=VK_BLEND_FACTOR_ONE,.dstColorBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
            .colorBlendOp=VK_BLEND_OP_ADD,.srcAlphaBlendFactor=VK_BLEND_FACTOR_ONE,
            .dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,.alphaBlendOp=VK_BLEND_OP_ADD,.colorWriteMask=15};
        VkPipelineColorBlendStateCreateInfo cb={.sType=VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
            .attachmentCount=1,.pAttachments=&att};
        const VkDynamicState dynamic[2]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo ds={.sType=VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,.dynamicStateCount=2,.pDynamicStates=dynamic};
        VkGraphicsPipelineCreateInfo gci={.sType=VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,.stageCount=2,.pStages=stages,
            .pVertexInputState=&vin,.pInputAssemblyState=&ia,.pViewportState=&vps,.pRasterizationState=&rs,
            .pMultisampleState=&ms,.pColorBlendState=&cb,.pDynamicState=&ds,.layout=layout,.renderPass=pass};
        CHECK(D(vkCreateGraphicsPipelines)(device,VK_NULL_HANDLE,1,&gci,NULL,&pipelines[kind]));
        say("pipeline %d compiled",kind);
    }
    VkCommandPoolCreateInfo cpi={.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    VkCommandPool cmdPool;
    CHECK(D(vkCreateCommandPool)(device,&cpi,NULL,&cmdPool));
    VkCommandBufferAllocateInfo cai={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,.commandPool=cmdPool,
        .level=VK_COMMAND_BUFFER_LEVEL_PRIMARY,.commandBufferCount=1};
    VkFenceCreateInfo fi={.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence fence;
    CHECK(D(vkCreateFence)(device,&fi,NULL,&fence));
    VkCommandBufferBeginInfo bi={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    uint64_t lastUs=0;
    const VkImageSubresourceLayers layers={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
    #define RUN(CMD,WHAT) do { \
        CHECK(D(vkEndCommandBuffer)(CMD)); \
        VkSubmitInfo si_={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=1,.pCommandBuffers=&CMD}; \
        say("submit %s",WHAT); \
        const uint64_t from_=clock_gettime_nsec_np(CLOCK_UPTIME_RAW); \
        CHECK(D(vkQueueSubmit)(queue,1,&si_,fence)); \
        CHECK(D(vkWaitForFences)(device,1,&fence,VK_TRUE,20000000000ull)); \
        lastUs=(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)-from_)/1000; \
        CHECK(D(vkResetFences)(device,1,&fence)); \
        say("done %s us=%llu",WHAT,(unsigned long long)lastUs); } while (0)
    {
        // The texture's texels, from the CPU.
        VkCommandBuffer cmd;
        CHECK(D(vkAllocateCommandBuffers)(device,&cai,&cmd));
        CHECK(D(vkBeginCommandBuffer)(cmd,&bi));
        VkImageMemoryBarrier toDst={.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT,
            .oldLayout=VK_IMAGE_LAYOUT_UNDEFINED,.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,.image=texture,
            .subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
        D(vkCmdPipelineBarrier)(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,NULL,0,NULL,1,&toDst);
        VkBufferImageCopy up={.imageSubresource=layers,.imageExtent={TexSide,TexSide,1}};
        D(vkCmdCopyBufferToImage)(cmd,staging,texture,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&up);
        VkImageMemoryBarrier toRead=toDst;
        toRead.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;toRead.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
        toRead.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;toRead.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        D(vkCmdPipelineBarrier)(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,0,NULL,0,NULL,1,&toRead);
        RUN(cmd,"texture");
    }
    stepEnd(0);
    for (unsigned t=0;t<2;t++) {
        const uint32_t w=targets[t].w,h=targets[t].h;
        VkImage target;
        VkImageView targetView;
        if (makeImage(w,h,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT,&target,&targetView)) return 1;
        VkFramebufferCreateInfo fci={.sType=VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,.renderPass=pass,
            .attachmentCount=1,.pAttachments=&targetView,.width=w,.height=h,.layers=1};
        VkFramebuffer fb,fbMid;
        CHECK(D(vkCreateFramebuffer)(device,&fci,NULL,&fb));
        // rc11: an image of the same size to draw into first and sample after.
        VkImage mid;
        VkImageView midView;
        if (makeImage(w,h,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT,&mid,&midView)) return 1;
        fci.renderPass=passMid;fci.pAttachments=&midView;
        CHECK(D(vkCreateFramebuffer)(device,&fci,NULL,&fbMid));
        VkDescriptorSet setMid;
        CHECK(D(vkAllocateDescriptorSets)(device,&dai,&setMid));
        VkDescriptorImageInfo infoMid={sampler,midView,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet writeMid={.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,.dstSet=setMid,.descriptorCount=1,
            .descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,.pImageInfo=&infoMid};
        D(vkUpdateDescriptorSets)(device,1,&writeMid,0,NULL);
        VkBuffer result,result2=VK_NULL_HANDLE;
        void *pixels,*pixels2=NULL;
        if (makeBuffer(w*h*4,VK_BUFFER_USAGE_TRANSFER_DST_BIT,&result,&pixels)) return 1;
        // rc10: the GPU's picture is read a second time, in a submission of its own.
        if (again && makeBuffer(w*h*4,VK_BUFFER_USAGE_TRANSFER_DST_BIT,&result2,&pixels2)) return 1;
        for (unsigned scene=0;scene<Scenes;scene++) {
            if (was("scene:%s:%u:%u",label,t,scene)) {say("LEFT OUT scene %u/%u: it reset the machine in an earlier run",t,scene);continue;}
            stepBegin("scene:%s:%u:%u",label,t,scene);
            memset(pixels,0x5a,w*h*4);
            VkCommandBuffer cmd;
            CHECK(D(vkAllocateCommandBuffers)(device,&cai,&cmd));
            CHECK(D(vkBeginCommandBuffer)(cmd,&bi));
            // The scene's commands: recorded once for the picture, and again for each timing.
            VkPipeline *const all=pipelines;
            const VkBufferImageCopy down={.imageSubresource=layers,.imageExtent={w,h,1}};
            void (^encode)(VkCommandBuffer)=^(VkCommandBuffer cmd) {
                VkClearValue clear={.color={.float32={51/255.f,102/255.f,153/255.f,1}}};
                // Scene 4 is scene 3 drawn into the other image, which the target's pass then samples.
                const unsigned level=scene<4 ? scene:3;
                const int twice=scene==4;
                VkRenderPassBeginInfo rbi={.sType=VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,.renderPass=twice ? passMid:pass,
                    .framebuffer=twice ? fbMid:fb,.renderArea={{0,0},{w,h}},.clearValueCount=1,.pClearValues=&clear};
                D(vkCmdBeginRenderPass)(cmd,&rbi,VK_SUBPASS_CONTENTS_INLINE);
                VkViewport vp={0,0,w,h,0,1};
                VkRect2D scissor={{0,0},{w,h}};
                D(vkCmdSetViewport)(cmd,0,1,&vp);
                D(vkCmdSetScissor)(cmd,0,1,&scissor);
                D(vkCmdBindDescriptorSets)(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,0,1,&set,0,NULL);
                struct Draw d={.size={w,h}};
                #define DRAW(KIND,X0,Y0,X1,Y1,R,G,B,A) do { \
                    d.rect[0]=(X0);d.rect[1]=(Y0);d.rect[2]=(X1);d.rect[3]=(Y1);d.origin[0]=(int)(X0);d.origin[1]=(int)(Y0); \
                    d.color[0]=(R)/255.f;d.color[1]=(G)/255.f;d.color[2]=(B)/255.f;d.color[3]=(A)/255.f; \
                    D(vkCmdBindPipeline)(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,all[KIND]); \
                    D(vkCmdPushConstants)(cmd,layout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(d),&d); \
                    D(vkCmdDraw)(cmd,4,1,0,0); } while (0)
                if (level>=1) {
                    // Opaque rectangles: across the target, at its edges, one pixel wide.
                    DRAW(0,8,8,w/2,h/2,255,0,0,255);
                    DRAW(0,w/2,h/2,w-8,h-8,0,255,0,255);
                    DRAW(0,0,h-3,w,h,0,0,255,255);
                    DRAW(0,w-1,0,w,h,255,255,0,255);
                    DRAW(0,w/4,h/4,w/4+97,h/4+53,34,68,136,255);
                    for (unsigned i=0;i<12;i++) DRAW(0,16+i*(w/13),h/2-20,17+i*(w/13)+i,h/2+i,17*i,255-17*i,119,255);
                }
                if (level>=2) {
                    // Texels, one for one: opaque, with the texture's own alpha left in the target.
                    DRAW(1,24,24,24+TexSide,24+TexSide,255,255,255,255);
                    DRAW(1,w-TexSide-9,h-TexSide-11,w-9,h-11,255,255,255,255);
                }
                if (level>=3) {
                    // The same texels over what is below them.
                    DRAW(2,40,40,40+TexSide,40+TexSide,255,255,255,255);
                    DRAW(2,w/2-32,h/2-32,w/2+32,h/2+32,255,255,255,255);
                    DRAW(2,w-TexSide-40,8,w-40,8+TexSide,255,255,255,255);
                }
                D(vkCmdEndRenderPass)(cmd);
                // The same dependency as the render pass can carry, said afterwards.
                VkImageMemoryBarrier wrote={.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                    .srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,
                    .subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
                if (twice) {
                    if (sync==2) {
                        wrote.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;wrote.image=mid;
                        wrote.oldLayout=wrote.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                        D(vkCmdPipelineBarrier)(cmd,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                                0,0,NULL,0,NULL,1,&wrote);
                    }
                    rbi.renderPass=pass;rbi.framebuffer=fb;
                    D(vkCmdBeginRenderPass)(cmd,&rbi,VK_SUBPASS_CONTENTS_INLINE);
                    D(vkCmdSetViewport)(cmd,0,1,&vp);
                    D(vkCmdSetScissor)(cmd,0,1,&scissor);
                    D(vkCmdBindDescriptorSets)(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,0,1,&setMid,0,NULL);
                    // Every pixel of the target is the same pixel of the image drawn just before.
                    DRAW(1,0,0,w,h,255,255,255,255);
                    D(vkCmdEndRenderPass)(cmd);
                }
                if (sync==2) {
                    wrote.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;wrote.image=target;
                    wrote.oldLayout=wrote.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
                    D(vkCmdPipelineBarrier)(cmd,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
                                            0,0,NULL,0,NULL,1,&wrote);
                }
                D(vkCmdCopyImageToBuffer)(cmd,target,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,result,1,&down);
            };
            encode(cmd);
            char what[64];
            snprintf(what,sizeof(what),"scene %ux%u/%u",w,h,scene);
            RUN(cmd,what);
            char path[1024];
            snprintf(path,sizeof(path),"%s/%s-%u-%u.raw",directory,label,t,scene);
            FILE *f=fopen(path,"wb");
            if (!f || fwrite(pixels,4,w*h,f)!=w*h || fclose(f)) {say("FAIL cannot write %s",path);return 1;}
            say("saved scene %u/%u first=%08x centre=%08x",t,scene,*(uint32_t *)pixels,((uint32_t *)pixels)[(h/2)*w+w/2]);
            stepEnd(0);
            if (!again) continue;
            if (was("late:%s:%u:%u",label,t,scene)) {say("LEFT OUT the later read of %u/%u: it reset the machine in an earlier run",t,scene);continue;}
            stepBegin("late:%s:%u:%u",label,t,scene);
            memset(pixels2,0x5a,w*h*4);
            VkCommandBuffer after;
            CHECK(D(vkAllocateCommandBuffers)(device,&cai,&after));
            CHECK(D(vkBeginCommandBuffer)(after,&bi));
            D(vkCmdCopyImageToBuffer)(after,target,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,result2,1,&down);
            snprintf(what,sizeof(what),"read %ux%u/%u",w,h,scene);
            RUN(after,what);
            snprintf(path,sizeof(path),"%s/%s-late-%u-%u.raw",directory,label,t,scene);
            f=fopen(path,"wb");
            if (!f || fwrite(pixels2,4,w*h,f)!=w*h || fclose(f)) {say("FAIL cannot write %s",path);return 1;}
            say("kept read %u/%u first=%08x centre=%08x same=%d",t,scene,*(uint32_t *)pixels2,((uint32_t *)pixels2)[(h/2)*w+w/2],
                !memcmp(pixels,pixels2,w*h*4));
            stepEnd(0);
            // rc11: the scene's commands again, each time in a new command buffer, for
            // the time from submission to completion.
            if (was("time:%s:%u:%u",label,t,scene)) {say("LEFT OUT the timing of %u/%u: it reset the machine in an earlier run",t,scene);continue;}
            stepBegin("time:%s:%u:%u",label,t,scene);
            uint64_t took[Repeats];
            for (unsigned k=0;k<Repeats;k++) {
                VkCommandBuffer more;
                CHECK(D(vkAllocateCommandBuffers)(device,&cai,&more));
                CHECK(D(vkBeginCommandBuffer)(more,&bi));
                encode(more);
                CHECK(D(vkEndCommandBuffer)(more));
                VkSubmitInfo si={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=1,.pCommandBuffers=&more};
                const uint64_t from=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
                CHECK(D(vkQueueSubmit)(queue,1,&si,fence));
                CHECK(D(vkWaitForFences)(device,1,&fence,VK_TRUE,20000000000ull));
                took[k]=(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)-from)/1000;
                CHECK(D(vkResetFences)(device,1,&fence));
            }
            for (unsigned a=1;a<Repeats;a++) for (unsigned b=a;b && took[b]<took[b-1];b--) {const uint64_t x=took[b];took[b]=took[b-1];took[b-1]=x;}
            say("time scene %u/%u least=%llu median=%llu most=%llu same=%d",t,scene,(unsigned long long)took[0],
                (unsigned long long)took[Repeats/2],(unsigned long long)took[Repeats-1],!memcmp(pixels,pixels2,w*h*4));
            stepEnd(0);
        }
    }
    CHECK(D(vkDeviceWaitIdle)(device));
    say("PASS scenes");
    return 0;
}

// ---- scenes: Metal, through the front end in use today ----
@protocol SurfaceFrontDevice
- (id)initWithAcceleratorPort:(unsigned)accelerator;
@end
#define MCHECK(X,WHAT) do { if (!(X)) { say("FAIL %s (line %d)%s%s",WHAT,__LINE__,error ? ": ":"", \
    error ? error.localizedDescription.UTF8String:""); return 1; } } while (0)
// rc13: what a window server uses beyond the five scenes of stage 1. Scenes 0
// to 4 are those of the Vulkan parts; the others exist in Metal only.
enum { SceneSurfaceTarget=5, SceneSurfaceSource, SceneSurfaceUpdate, SceneCopy, SceneScissor, SceneDepth, SceneSamples,
       SceneLinear, SceneLayers, SceneRedraw, SceneFormats, MetalFormats=11, MetalScenes=SceneFormats+MetalFormats, MetalTargets=3 };
static const struct { uint32_t w,h; } metalTargets[MetalTargets]={{256,256},{1280,800},{2880,1920}};
static const struct { MTLPixelFormat format; const char *name; } metalFormats[MetalFormats]={
    {MTLPixelFormatBGRA8Unorm_sRGB,"bgra8-srgb"},{MTLPixelFormatRGBA8Unorm,"rgba8"},{MTLPixelFormatRGBA8Unorm_sRGB,"rgba8-srgb"},
    {MTLPixelFormatRGBA16Float,"rgba16f"},{MTLPixelFormatBGR10A2Unorm,"bgr10a2"},{MTLPixelFormatRGB10A2Unorm,"rgb10a2"},
    {MTLPixelFormatR8Unorm,"r8"},{MTLPixelFormatRG8Unorm,"rg8"},{MTLPixelFormatR16Float,"r16f"},{MTLPixelFormatRG16Float,"rg16f"},
    {MTLPixelFormatA8Unorm,"a8"}};
static const char *metalSceneName(unsigned scene) {
    static const char *const names[]={"clear","rectangles","texels","blending","draw-then-sample","surface-target","surface-source",
                                      "surface-update","texture-copy","viewport-scissor","depth-stencil","multisample","linear-filter","layers",
                                      "surface-redraw"};
    return scene<SceneFormats ? names[scene]:scene<MetalScenes ? metalFormats[scene-SceneFormats].name:"?";
}
// The panel-sized target takes the scenes a compositor's frame is made of;
// rc14: and those over an IOSurface, where copying the pages cost the most.
static int metalHas(unsigned t,unsigned scene) {
    return scene<MetalScenes && (t<2 || scene==3 || scene==4 || scene==SceneLayers || scene==SceneSurfaceTarget ||
                                 scene==SceneSurfaceSource || scene==SceneRedraw);
}
// How far a channel may be from the CPU's: nothing where there is no
// arithmetic; one code where there is blending or a conversion of format; two
// where texels are filtered. rc14: three for the two sRGB formats. Measured
// on the Surface with rc13, the CPU's renderer and the GPU are each up to
// three codes from exact arithmetic there, the GPU in fewer pixels
// (srgb_check.py does that sum for the pictures of a run).
static unsigned metalTolerance(unsigned scene) {
    if (scene==SceneFormats || scene==SceneFormats+2) return 3;
    return scene<3 || scene==SceneSurfaceSource || scene==SceneSurfaceUpdate ? 0:scene==SceneLinear ? 2:1;
}
static uint32_t surfacePixel(unsigned x,unsigned y,unsigned round) {
    return 0xff000000u|(((x*5+y*3+round*97)&255)<<16)|(((x^y)+round*31)&255)<<8|((x+y*7+round*13)&255);
}
static int metalScenes(const char *front,const char *directory,const char *label) {
    const int again=strcmp(label,"metal-cpu")!=0;
    if (was("setup:%s",label)) {say("STOP setting up %s reset the machine in an earlier run",label);return 3;}
    stepBegin("setup:%s",label);
    __block NSError *error=nil;
    NSBundle *bundle=[NSBundle bundleWithPath:@(front)];
    MCHECK(bundle && [bundle loadAndReturnError:&error],"front end");
    say("front end loaded");
    // rc15: the plug-in of the native route has the same front end under a class name of its own (route.sh).
    const char *named=getenv("SURFACE_NATIVE_CLASS");
    Class kind=[bundle classNamed:named && *named ? @(named):@"XnuCpuMetalDevice"];
    MCHECK(kind,"device class");
    id<MTLDevice> dev=(id<MTLDevice>)[(id<SurfaceFrontDevice>)[kind alloc] initWithAcceleratorPort:0];
    MCHECK(dev,"device");
    say("device \"%s\"",dev.name.UTF8String);
    id<MTLCommandQueue> queue=[dev newCommandQueue];
    MCHECK(queue,"queue");
    dispatch_data_t blob=dispatch_data_create(metallib_scenes,sizeof(metallib_scenes),NULL,DISPATCH_DATA_DESTRUCTOR_DEFAULT);
    id<MTLLibrary> library=[dev newLibraryWithData:blob error:&error];
    MCHECK(library,"library");
    // A pipeline for each use: which fragment function (0 flat, 1 texels, 2 texels
    // over what is there, 3 the image stretched and filtered), for which colour
    // format, with or without depth and stencil, with how many samples.
    NSMutableDictionary<NSString *,id> *made=[NSMutableDictionary dictionary];
    id<MTLRenderPipelineState> (^pipeline)(int,MTLPixelFormat,BOOL,NSUInteger)=^id<MTLRenderPipelineState>(int k,MTLPixelFormat format,BOOL deep,NSUInteger samples) {
        NSString *key=[NSString stringWithFormat:@"%d/%lu/%d/%lu",k,(unsigned long)format,deep,(unsigned long)samples];
        if (made[key]) return made[key]==NSNull.null ? nil:made[key];
        MTLRenderPipelineDescriptor *pd=[MTLRenderPipelineDescriptor new];
        pd.vertexFunction=[library newFunctionWithName:deep ? @"deep_vs":@"rect_vs"];
        pd.fragmentFunction=[library newFunctionWithName:k==0 ? @"flat_fs":k==3 ? @"scaled_fs":@"texel_fs"];
        pd.colorAttachments[0].pixelFormat=format;
        pd.colorAttachments[0].blendingEnabled=k==2;
        pd.colorAttachments[0].sourceRGBBlendFactor=pd.colorAttachments[0].sourceAlphaBlendFactor=MTLBlendFactorOne;
        pd.colorAttachments[0].destinationRGBBlendFactor=pd.colorAttachments[0].destinationAlphaBlendFactor=MTLBlendFactorOneMinusSourceAlpha;
        if (deep) pd.depthAttachmentPixelFormat=pd.stencilAttachmentPixelFormat=MTLPixelFormatDepth32Float_Stencil8;
        pd.rasterSampleCount=samples;
        NSError *why=nil;
        id<MTLRenderPipelineState> state=pd.vertexFunction && pd.fragmentFunction ? [dev newRenderPipelineStateWithDescriptor:pd error:&why]:nil;
        if (!state) say("no pipeline %s: %s",key.UTF8String,why ? why.localizedDescription.UTF8String:"no function");
        made[key]=state ?: (id)NSNull.null;
        return state;
    };
    for (int k=0;k<3;k++) {
        MCHECK(pipeline(k,MTLPixelFormatBGRA8Unorm,NO,1),"pipeline");
        say("pipeline %d compiled",k);
    }
    MTLTextureDescriptor *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:TexSide height:TexSide mipmapped:NO];
    td.usage=MTLTextureUsageShaderRead;
    td.storageMode=MTLStorageModeShared;
    id<MTLTexture> texture=[dev newTextureWithDescriptor:td];
    MCHECK(texture,"texture");
    static uint32_t texels[TexSide*TexSide];
    for (unsigned y=0;y<TexSide;y++) for (unsigned x=0;x<TexSide;x++) texels[y*TexSide+x]=texel(x,y);
    [texture replaceRegion:MTLRegionMake2D(0,0,TexSide,TexSide) mipmapLevel:0 withBytes:texels bytesPerRow:TexSide*4];
    MTLSamplerDescriptor *sd=[MTLSamplerDescriptor new];
    sd.minFilter=sd.magFilter=MTLSamplerMinMagFilterLinear;
    sd.sAddressMode=sd.tAddressMode=MTLSamplerAddressModeClampToEdge;
    id<MTLSamplerState> linear=[dev newSamplerStateWithDescriptor:sd];
    // Depth and stencil: nearer wins and marks the stencil; the mark alone decides.
    MTLDepthStencilDescriptor *dd=[MTLDepthStencilDescriptor new];
    dd.depthCompareFunction=MTLCompareFunctionLess;
    dd.depthWriteEnabled=YES;
    MTLStencilDescriptor *mark=[MTLStencilDescriptor new];
    mark.depthStencilPassOperation=MTLStencilOperationReplace;
    dd.frontFaceStencil=dd.backFaceStencil=mark;
    id<MTLDepthStencilState> nearer=[dev newDepthStencilStateWithDescriptor:dd];
    dd=[MTLDepthStencilDescriptor new];
    dd.depthCompareFunction=MTLCompareFunctionAlways;
    MTLStencilDescriptor *marked=[MTLStencilDescriptor new];
    marked.stencilCompareFunction=MTLCompareFunctionEqual;
    dd.frontFaceStencil=dd.backFaceStencil=marked;
    id<MTLDepthStencilState> onMark=[dev newDepthStencilStateWithDescriptor:dd];
    say("done texture");
    stepEnd(0);
    for (unsigned t=0;t<MetalTargets;t++) {
        const uint32_t w=metalTargets[t].w,h=metalTargets[t].h;
        td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:w height:h mipmapped:NO];
        td.usage=MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead;
        td.storageMode=MTLStorageModePrivate;
        id<MTLTexture> target=[dev newTextureWithDescriptor:td],mid=[dev newTextureWithDescriptor:td];
        id<MTLBuffer> result=[dev newBufferWithLength:w*h*4 options:MTLResourceStorageModeShared];
        id<MTLBuffer> result2=[dev newBufferWithLength:w*h*4 options:MTLResourceStorageModeShared];
        MCHECK(target && mid && result && result2,"target");
        // What only some scenes need is made when the first of them asks, and
        // a scene whose needs the device does not meet is left out, not failed.
        __block id<MTLTexture> deepTexture=nil,manyTexture=nil,surfaceTexture=nil,sourceTexture=nil;
        __block IOSurfaceRef surface=NULL,source=NULL;
        NSMutableDictionary<NSNumber *,id<MTLTexture>> *formatted=[NSMutableDictionary dictionary];
        id<MTLTexture> (^make)(MTLPixelFormat,MTLTextureUsage,NSUInteger,IOSurfaceRef)=^id<MTLTexture>(MTLPixelFormat format,MTLTextureUsage usage,NSUInteger samples,IOSurfaceRef over) {
            MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:w height:h mipmapped:NO];
            d.usage=usage;
            d.storageMode=over ? MTLStorageModeShared:MTLStorageModePrivate;
            if (samples>1) {d.textureType=MTLTextureType2DMultisample;d.sampleCount=samples;}
            return over ? [dev newTextureWithDescriptor:d iosurface:over plane:0]:[dev newTextureWithDescriptor:d];
        };
        IOSurfaceRef (^newSurface)(void)=^IOSurfaceRef(void) {
            return IOSurfaceCreate((__bridge CFDictionaryRef)@{(id)kIOSurfaceWidth:@(w),(id)kIOSurfaceHeight:@(h),(id)kIOSurfaceBytesPerElement:@4,
                (id)kIOSurfaceBytesPerRow:@(w*4),(id)kIOSurfacePixelFormat:@((unsigned)'BGRA')});
        };
        void (^fill)(IOSurfaceRef,unsigned)=^(IOSurfaceRef s,unsigned round) {
            IOSurfaceLock(s,0,NULL);
            uint8_t *base=IOSurfaceGetBaseAddress(s);
            const size_t row=IOSurfaceGetBytesPerRow(s);
            for (unsigned y=0;y<h;y++) {
                uint32_t *line=(uint32_t *)(base+y*row);
                for (unsigned x=0;x<w;x++) line[x]=surfacePixel(x,y,round);
            }
            IOSurfaceUnlock(s,0,NULL);
        };
        void (^readBack)(id<MTLCommandBuffer>,id<MTLTexture>,id<MTLBuffer>)=^(id<MTLCommandBuffer> cb,id<MTLTexture> from,id<MTLBuffer> into) {
            id<MTLBlitCommandEncoder> blit=[cb blitCommandEncoder];
            [blit copyFromTexture:from sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0) sourceSize:MTLSizeMake(w,h,1)
                         toBuffer:into destinationOffset:0 destinationBytesPerRow:w*4 destinationBytesPerImage:w*h*4];
            [blit endEncoding];
        };
        for (unsigned scene=0;scene<MetalScenes;scene++) {
            if (!metalHas(t,scene)) continue;
            if (was("scene:%s:%u:%u",label,t,scene)) {say("LEFT OUT scene %u/%u: it reset the machine in an earlier run",t,scene);continue;}
            stepBegin("scene:%s:%u:%u",label,t,scene);
            memset(result.contents,0x5a,w*h*4);
            const int twice=scene==4 || scene==SceneCopy || scene>=SceneFormats;
            const int onSurface=scene==SceneSurfaceTarget || scene==SceneRedraw,fromSurface=scene==SceneSurfaceSource || scene==SceneSurfaceUpdate;
            const MTLPixelFormat middle=scene>=SceneFormats ? metalFormats[scene-SceneFormats].format:MTLPixelFormatBGRA8Unorm;
            // What this scene needs beyond the target.
            int lacking=0;
            if (scene==SceneDepth && !deepTexture) deepTexture=make(MTLPixelFormatDepth32Float_Stencil8,MTLTextureUsageRenderTarget,1,NULL);
            if (scene==SceneSamples && !manyTexture) manyTexture=make(MTLPixelFormatBGRA8Unorm,MTLTextureUsageRenderTarget,4,NULL);
            if (onSurface && !surfaceTexture) {
                surface=newSurface();
                if (surface) surfaceTexture=make(MTLPixelFormatBGRA8Unorm,MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead,1,surface);
            }
            if (fromSurface && !sourceTexture) {
                source=newSurface();
                if (source) {fill(source,1);sourceTexture=make(MTLPixelFormatBGRA8Unorm,MTLTextureUsageShaderRead,1,source);}
            }
            if (scene>=SceneFormats && !formatted[@(scene)]) {
                id<MTLTexture> fresh=make(middle,MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead,1,NULL);
                if (fresh) formatted[@(scene)]=fresh;
            }
            id<MTLTexture> first=scene>=SceneFormats ? formatted[@(scene)]:scene==4 || scene==SceneCopy ? mid:onSurface ? surfaceTexture:target;
            const NSUInteger samples=scene==SceneSamples ? 4:1;
            const BOOL deep=scene==SceneDepth;
            lacking|=!first || (scene==SceneDepth && (!deepTexture || !nearer || !onMark)) || (scene==SceneSamples && !manyTexture) ||
                     (fromSurface && !sourceTexture) || (scene==SceneLinear && !linear);
            for (int k=0;k<4 && !lacking;k++) if (k<3 || scene==SceneLinear) lacking|=!pipeline(k,middle,deep,samples);
            if (lacking) {
                say("NOT DRAWN scene %u/%u %s: this device lacks something it needs",t,scene,metalSceneName(scene));
                stepEnd(0);
                continue;
            }
            // The scene's commands: one command buffer with its drawing and the read after it.
            void (^encode)(id<MTLCommandBuffer>)=^(id<MTLCommandBuffer> cb) {
                const unsigned level=scene<=2 ? scene:3;
                MTLRenderPassDescriptor *pass=[MTLRenderPassDescriptor renderPassDescriptor];
                pass.colorAttachments[0].texture=samples>1 ? manyTexture:first;
                pass.colorAttachments[0].loadAction=MTLLoadActionClear;
                pass.colorAttachments[0].storeAction=samples>1 ? MTLStoreActionMultisampleResolve:MTLStoreActionStore;
                if (samples>1) pass.colorAttachments[0].resolveTexture=first;
                pass.colorAttachments[0].clearColor=MTLClearColorMake(51/255.,102/255.,153/255.,1);
                if (deep) {
                    pass.depthAttachment.texture=pass.stencilAttachment.texture=deepTexture;
                    pass.depthAttachment.loadAction=pass.stencilAttachment.loadAction=MTLLoadActionClear;
                    pass.depthAttachment.storeAction=pass.stencilAttachment.storeAction=MTLStoreActionDontCare;
                    pass.depthAttachment.clearDepth=1;
                }
                id<MTLRenderCommandEncoder> enc=[cb renderCommandEncoderWithDescriptor:pass];
                struct Draw d={.size={w,h}};
                MTLPixelFormat format=middle;
                #define MDRAW(KIND,IMAGE,X0,Y0,X1,Y1,R,G,B,A) do { \
                    d.rect[0]=(X0);d.rect[1]=(Y0);d.rect[2]=(X1);d.rect[3]=(Y1);d.origin[0]=(int)(X0);d.origin[1]=(int)(Y0); \
                    d.color[0]=(R)/255.f;d.color[1]=(G)/255.f;d.color[2]=(B)/255.f;d.color[3]=(A)/255.f; \
                    [enc setRenderPipelineState:pipeline(KIND,format,deep,samples)]; \
                    [enc setVertexBytes:&d length:sizeof(d) atIndex:0]; \
                    [enc setFragmentBytes:&d length:sizeof(d) atIndex:0]; \
                    if (KIND) [enc setFragmentTexture:IMAGE atIndex:0]; \
                    [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4]; } while (0)
                if (fromSurface) {
                    // Every pixel of the target is the same pixel of what the CPU wrote into the IOSurface.
                    MDRAW(1,sourceTexture,0,0,w,h,255,255,255,255);
                } else if (scene==SceneScissor) {
                    // A viewport of the middle half, wholly covered; then the whole target, cut to a rectangle.
                    [enc setViewport:(MTLViewport){w/4,h/4,w/2,h/2,0,1}];
                    MDRAW(0,texture,0,0,w,h,255,0,0,255);
                    [enc setViewport:(MTLViewport){0,0,w,h,0,1}];
                    [enc setScissorRect:(MTLScissorRect){w/8,h/8,w/4,h/4}];
                    MDRAW(0,texture,0,0,w,h,0,255,0,255);
                    [enc setScissorRect:(MTLScissorRect){w/2,h/2+5,w/2-7,h/3}];
                    MDRAW(2,texture,w/2,h/2,w/2+TexSide,h/2+TexSide,255,255,255,255);
                } else if (scene==SceneDepth) {
                    // Green is nearest and marks the stencil. Red, farther, shows only beside it.
                    // Blue ignores depth and shows only on the mark; yellow, nearer still, covers a corner of it all.
                    float z=0.5f;
                    [enc setDepthStencilState:nearer];
                    [enc setStencilReferenceValue:1];
                    [enc setVertexBytes:&z length:sizeof(z) atIndex:1];
                    MDRAW(0,texture,w/4,h/4,3*w/4,3*h/4,0,255,0,255);
                    z=0.75f;
                    [enc setStencilReferenceValue:0];
                    [enc setVertexBytes:&z length:sizeof(z) atIndex:1];
                    MDRAW(0,texture,8,8,w/2,h/2,255,0,0,255);
                    z=0.25f;
                    [enc setStencilReferenceValue:2];
                    [enc setVertexBytes:&z length:sizeof(z) atIndex:1];
                    MDRAW(0,texture,w/2,h/2,w-8,h-8,255,255,0,255);
                    [enc setDepthStencilState:onMark];
                    [enc setStencilReferenceValue:1];
                    MDRAW(0,texture,w/3,0,2*w/3,h,0,0,255,255);
                } else if (scene==SceneLinear) {
                    // The 64 texels over 192 and over 40 pixels, filtered; and over the whole width.
                    [enc setFragmentSamplerState:linear atIndex:0];
                    MDRAW(3,texture,16,16,16+3*TexSide,16+3*TexSide,255,255,255,255);
                    MDRAW(3,texture,w-56,h-56,w-16,h-16,255,255,255,255);
                    MDRAW(3,texture,0,h/2,w,h/2+24,255,255,255,255);
                } else if (scene==SceneLayers) {
                    // A frame as a compositor draws it: a background, opaque windows, and many layers over what is below.
                    MDRAW(0,texture,0,0,w,h,24,28,36,255);
                    for (unsigned i=0;i<16;i++) {
                        const unsigned x=(i*2654435761u>>8)%(w-w/3),y=(i*40503u+7)%(h-h/3);
                        MDRAW(0,texture,x,y,x+w/3,y+h/3,40+i*12,200-i*9,90+i*5,255);
                    }
                    for (unsigned i=0;i<64;i++) {
                        const unsigned x=(i*2246822519u>>9)%(w-TexSide),y=(i*3266489917u>>11)%(h-TexSide);
                        MDRAW(2,texture,x,y,x+TexSide,y+TexSide,255,255,255,255);
                    }
                } else {
                    if (level>=1) {
                        MDRAW(0,texture,8,8,w/2,h/2,255,0,0,255);
                        MDRAW(0,texture,w/2,h/2,w-8,h-8,0,255,0,255);
                        MDRAW(0,texture,0,h-3,w,h,0,0,255,255);
                        MDRAW(0,texture,w-1,0,w,h,255,255,0,255);
                        MDRAW(0,texture,w/4,h/4,w/4+97,h/4+53,34,68,136,255);
                        for (unsigned i=0;i<12;i++) MDRAW(0,texture,16+i*(w/13),h/2-20,17+i*(w/13)+i,h/2+i,17*i,255-17*i,119,255);
                    }
                    if (level>=2) {
                        MDRAW(1,texture,24,24,24+TexSide,24+TexSide,255,255,255,255);
                        MDRAW(1,texture,w-TexSide-9,h-TexSide-11,w-9,h-11,255,255,255,255);
                    }
                    if (level>=3) {
                        MDRAW(2,texture,40,40,40+TexSide,40+TexSide,255,255,255,255);
                        MDRAW(2,texture,w/2-32,h/2-32,w/2+32,h/2+32,255,255,255,255);
                        MDRAW(2,texture,w-TexSide-40,8,w-40,8+TexSide,255,255,255,255);
                    }
                }
                [enc endEncoding];
                if (scene==SceneCopy) {
                    // The picture goes to the target as a copy between textures, in two pieces.
                    id<MTLBlitCommandEncoder> blit=[cb blitCommandEncoder];
                    [blit copyFromTexture:mid sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0) sourceSize:MTLSizeMake(w/2,h,1)
                                toTexture:target destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0,0,0)];
                    [blit copyFromTexture:mid sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(w/2,0,0) sourceSize:MTLSizeMake(w-w/2,h,1)
                                toTexture:target destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(w/2,0,0)];
                    [blit endEncoding];
                } else if (twice) {
                    // Every pixel of the target is the same pixel of the image drawn just before, whatever its format.
                    format=MTLPixelFormatBGRA8Unorm;
                    pass.colorAttachments[0].texture=target;
                    enc=[cb renderCommandEncoderWithDescriptor:pass];
                    MDRAW(1,first,0,0,w,h,255,255,255,255);
                    [enc endEncoding];
                }
                // An IOSurface's picture is read by the CPU from the IOSurface itself, after the command buffer.
                if (!onSurface) readBack(cb,target,result);
            };
            // The CPU changes the IOSurface between two command buffers; the second must draw the change.
            if (scene==SceneSurfaceUpdate) {
                fill(source,1);
                id<MTLCommandBuffer> before=[queue commandBuffer];
                encode(before);
                [before commit];
                [before waitUntilCompleted];
                fill(source,2);
            }
            // rc14. The GPU draws one colour into the IOSurface and the CPU reads
            // all of it, so that the CPU's caches hold those lines. The scene
            // is drawn over it then, and what the CPU reads next must be the scene.
            if (scene==SceneRedraw) {
                MTLRenderPassDescriptor *plain=[MTLRenderPassDescriptor renderPassDescriptor];
                plain.colorAttachments[0].texture=surfaceTexture;
                plain.colorAttachments[0].loadAction=MTLLoadActionClear;
                plain.colorAttachments[0].storeAction=MTLStoreActionStore;
                plain.colorAttachments[0].clearColor=MTLClearColorMake(204/255.,51/255.,17/255.,1);
                id<MTLCommandBuffer> before=[queue commandBuffer];
                [[before renderCommandEncoderWithDescriptor:plain] endEncoding];
                [before commit];
                [before waitUntilCompleted];
                error=before.error;
                MCHECK(before.status==MTLCommandBufferStatusCompleted,"command buffer");
                IOSurfaceLock(surface,kIOSurfaceLockReadOnly,NULL);
                const uint8_t *base=IOSurfaceGetBaseAddress(surface);
                const size_t row=IOSurfaceGetBytesPerRow(surface);
                unsigned other=0;
                for (unsigned y=0;y<h;y++) {
                    const uint32_t *line=(const uint32_t *)(base+y*row);
                    for (unsigned x=0;x<w;x++) other+=line[x]!=0xffcc3311u;
                }
                IOSurfaceUnlock(surface,kIOSurfaceLockReadOnly,NULL);
                say("first picture %u/%u other=%u",t,scene,other);
            }
            id<MTLCommandBuffer> cb=[queue commandBuffer];
            encode(cb);
            say("submit scene %ux%u/%u %s",w,h,scene,metalSceneName(scene));
            uint64_t from=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
            [cb commit];
            [cb waitUntilCompleted];
            const uint64_t us=(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)-from)/1000;
            error=cb.error;
            MCHECK(cb.status==MTLCommandBufferStatusCompleted,"command buffer");
            say("done scene %ux%u/%u us=%llu",w,h,scene,(unsigned long long)us);
            uint32_t *pixels=result.contents;
            if (onSurface) {
                IOSurfaceLock(surface,kIOSurfaceLockReadOnly,NULL);
                const uint8_t *base=IOSurfaceGetBaseAddress(surface);
                const size_t row=IOSurfaceGetBytesPerRow(surface);
                for (unsigned y=0;y<h;y++) memcpy(pixels+y*w,base+y*row,w*4);
                IOSurfaceUnlock(surface,kIOSurfaceLockReadOnly,NULL);
            }
            char path[1024];
            snprintf(path,sizeof(path),"%s/%s-%u-%u.raw",directory,label,t,scene);
            FILE *f=fopen(path,"wb");
            if (!f || fwrite(pixels,4,w*h,f)!=w*h || fclose(f)) {say("FAIL cannot write %s",path);return 1;}
            say("saved scene %u/%u first=%08x centre=%08x",t,scene,pixels[0],pixels[(h/2)*w+w/2]);
            stepEnd(0);
            if (!again) continue;
            if (was("late:%s:%u:%u",label,t,scene)) {say("LEFT OUT the later read of %u/%u: it reset the machine in an earlier run",t,scene);continue;}
            stepBegin("late:%s:%u:%u",label,t,scene);
            memset(result2.contents,0x5a,w*h*4);
            cb=[queue commandBuffer];
            readBack(cb,onSurface ? surfaceTexture:target,result2);
            say("submit read %ux%u/%u",w,h,scene);
            [cb commit];
            [cb waitUntilCompleted];
            error=cb.error;
            MCHECK(cb.status==MTLCommandBufferStatusCompleted,"command buffer");
            const uint32_t *pixels2=result2.contents;
            snprintf(path,sizeof(path),"%s/%s-late-%u-%u.raw",directory,label,t,scene);
            f=fopen(path,"wb");
            if (!f || fwrite(pixels2,4,w*h,f)!=w*h || fclose(f)) {say("FAIL cannot write %s",path);return 1;}
            say("kept read %u/%u first=%08x centre=%08x same=%d",t,scene,pixels2[0],pixels2[(h/2)*w+w/2],!memcmp(pixels,pixels2,w*h*4));
            stepEnd(0);
            if (was("time:%s:%u:%u",label,t,scene)) {say("LEFT OUT the timing of %u/%u: it reset the machine in an earlier run",t,scene);continue;}
            stepBegin("time:%s:%u:%u",label,t,scene);
            uint64_t took[Repeats];
            for (unsigned k=0;k<Repeats;k++) {
                cb=[queue commandBuffer];
                encode(cb);
                from=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
                [cb commit];
                [cb waitUntilCompleted];
                took[k]=(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)-from)/1000;
                error=cb.error;
                MCHECK(cb.status==MTLCommandBufferStatusCompleted,"command buffer");
            }
            for (unsigned a=1;a<Repeats;a++) for (unsigned b=a;b && took[b]<took[b-1];b--) {const uint64_t x=took[b];took[b]=took[b-1];took[b-1]=x;}
            say("time scene %u/%u least=%llu median=%llu most=%llu",t,scene,(unsigned long long)took[0],
                (unsigned long long)took[Repeats/2],(unsigned long long)took[Repeats-1]);
            stepEnd(0);
        }
        if (surface) CFRelease(surface);
        if (source) CFRelease(source);
    }
    say("PASS scenes");
    return 0;
}

// ---- the parts, as processes ----
// rc14: BORROW is how the kernel offers the caller's own pages to the driver
// (NativeService.h): 0 not at all, 1 cleaning the CPU's caches around every
// submission, 2 through leaves that go through the caches.
struct Part { const char *name,*debug; int gpu,sync,metal,borrow; };
// In this order. The Vulkan scenes of stage 1 in three configurations, as a
// check that nothing moved; then the Metal scenes through the front end, over
// the CPU and over the GPU in four configurations; the two stages of rc9 and
// register protection last, with direct rendering under it, as before.
// rc14: after the Metal parts that copy an IOSurface's pages, as until now,
// three that borrow them: cleaned, through the caches, and that with the
// driver's own choice of rendering; then borrowed pages by themselves, word
// by word, without the driver ("lent").
static const struct Part parts[]={{"raw",NULL,0,0,0,0},{"cpu",NULL,0,1,0,0},{"gpu-direct","sysmem,noubwc",1,1,0,0},
                                  {"gpu-tiled","gmem",1,1,0,0},{"gpu-default","",1,1,0,0},
                                  {"metal-cpu",NULL,0,1,1,0},{"metal-direct","sysmem,noubwc",1,1,1,0},
                                  {"metal-direct-ubwc","sysmem",1,1,1,0},{"metal-tiled","gmem",1,1,1,0},{"metal-default","",1,1,1,0},
                                  {"metal-borrow-clean","sysmem,noubwc",1,1,1,1},{"metal-borrow-snoop","sysmem,noubwc",1,1,1,2},
                                  {"metal-borrow-default","",1,1,1,2},{"lent",NULL,0,0,0,0},
                                  {"layout",NULL,0,0,0,0},{"ccu",NULL,0,0,0,0},{"protect",NULL,0,0,0,0},
                                  {"gpu-protected","sysmem,noubwc",1,1,0,0}};
enum { PartCount=sizeof(parts)/sizeof(parts[0]) };
static int child(int argc,char **argv) {
    // SurfaceNative --part NAME DIRECTORY CPU-DRIVER GPU-DRIVER
    if (argc!=6) return 2;
    char path[1024];
    const char *logs=getenv("SURFACE_NATIVE_LOGDIR"),*run=getenv("SURFACE_NATIVE_RUN");
    snprintf(path,sizeof(path),"%s/%s.log",logs && *logs ? logs:argv[3],argv[2]);
    trail=fopen(path,"w");
    if (!trail) return 2;
    if (run && *run) snprintf(runId,sizeof(runId),"%s",run);
    stepsLoad();
    const int signals[]={SIGABRT,SIGSEGV,SIGBUS,SIGILL,SIGFPE,SIGTRAP};
    for (unsigned i=0;i<sizeof(signals)/sizeof(signals[0]);i++) signal(signals[i],stopped);
    say("part %s pid %d version %d",argv[2],getpid(),Version);
    if (!strcmp(argv[2],"raw")) return raw();
    if (!strcmp(argv[2],"protect")) return stagePart("protect",8,9,16,15);
    if (!strcmp(argv[2],"layout")) return stagePart("layout",10,10,4,15);
    if (!strcmp(argv[2],"ccu")) return stagePart("ccu",11,11,4,15);
    if (!strcmp(argv[2],"lent")) return lentPart();
    // Frames that keep the colour cache (16), and back to whole frames.
    if (!strcmp(argv[2],"keep")) return stagePart("keep",1,0,4,31);
    if (!strcmp(argv[2],"restore")) return stagePart("restore",1,0,4,15);
    if (!strcmp(argv[2],"cpu")) return scenes(argv[4],argv[3],"cpu");
    // rc12: the Metal front end is the bundle that holds the CPU renderer.
    const char *given=getenv("SURFACE_NATIVE_FRONT");
    NSString *front=given && *given ? @(given):
        [[[@(argv[4]) stringByDeletingLastPathComponent] stringByDeletingLastPathComponent] stringByDeletingLastPathComponent];
    if (!strcmp(argv[2],"metal-cpu")) return metalScenes(front.fileSystemRepresentation,argv[3],"metal-cpu");
    const int place=placeFree();
    if (place==5) say("STOP the GPU service is closed");
    if (place) return place;
    // rc14: every part says how the driver may borrow pages, before the driver opens the device.
    unsigned borrow=0;
    for (unsigned i=0;i<PartCount;i++) if (!strcmp(parts[i].name,argv[2])) borrow=(unsigned)parts[i].borrow;
    if (was("borrow:%s",argv[2])) {say("STOP choosing how %s borrows pages reset the machine in an earlier run",argv[2]);return 3;}
    stepBegin("borrow:%s",argv[2]);
    const int chosen=borrowChoose(borrow);
    stepEnd(chosen);
    if (chosen) {say("STOP the kernel does not offer borrowed pages this way");return 1;}
    if (!strncmp(argv[2],"metal-",6)) return metalScenes(front.fileSystemRepresentation,argv[3],argv[2]);
    return scenes(argv[5],argv[3],argv[2]);
}
static NSString *logDirectory;
// rc14. What the front end and the driver said on standard error while a part
// ran: how often each of the front end's notes came ("metal2vulkan-degrade-…":
// what it did another way than Metal's own), and the first of each kind in
// its words, shortened. That is where it says whether an IOSurface's pages
// were copied, borrowed behind a copy, or drawn into where they are.
static NSDictionary *frontNotes(NSData *said) {
    NSString *text=[[NSString alloc] initWithData:said encoding:NSUTF8StringEncoding] ?: @"";
    NSMutableDictionary *counts=[NSMutableDictionary dictionary];
    NSMutableArray *first=[NSMutableArray array];
    NSRegularExpression *label=[NSRegularExpression regularExpressionWithPattern:@"\\[(metal2vulkan-[a-z0-9-]+)\\]" options:0 error:nil];
    for (NSString *line in [text componentsSeparatedByString:@"\n"]) {
        NSTextCheckingResult *m=[label firstMatchInString:line options:0 range:NSMakeRange(0,line.length)];
        NSString *kind=m ? [line substringWithRange:[m rangeAtIndex:1]]:[line hasPrefix:@"metal2vulkan"] ? @"unlabelled":nil;
        if (!kind) continue;
        const int seen=[counts[kind] intValue];
        counts[kind]=@(seen+1);
        if (!seen && first.count<96) [first addObject:line.length>900 ? [line substringToIndex:900]:line];
    }
    return @{@"counts":counts,@"first":first,@"bytes":@(said.length)};
}
static NSDictionary *run(const struct Part *part,NSString *directory,NSString *cpu,NSString *gpuDriver,unsigned seconds) {
    NSString *self=NSBundle.mainBundle.executablePath;
    const char *args[]={self.fileSystemRepresentation,"--part",part->name,directory.fileSystemRepresentation,
                        cpu.fileSystemRepresentation,gpuDriver.fileSystemRepresentation,NULL};
    NSMutableArray<NSString *> *env=[NSMutableArray array];
    [NSProcessInfo.processInfo.environment enumerateKeysAndObjectsUsingBlock:^(NSString *k,NSString *v,BOOL *stop) {
        (void)stop;
        if (![k hasPrefix:@"TU_DEBUG"] && ![k hasPrefix:@"MESA_SHADER"] && ![k hasPrefix:@"SURFACE_NATIVE_RUN"] &&
            ![k hasPrefix:@"SURFACE_NATIVE_SYNC"] && ![k hasPrefix:@"XNU_CPU_METAL_"] &&
            ![k hasPrefix:@"SURFACE_NATIVE_LOGDIR"]) [env addObject:[NSString stringWithFormat:@"%@=%@",k,v]];
    }];
    [env addObject:[NSString stringWithFormat:@"SURFACE_NATIVE_RUN=%s",runId]];
    [env addObject:[@"SURFACE_NATIVE_LOGDIR=" stringByAppendingString:logDirectory]];
    if (!getenv("TU_DARWIN_SERVICE")) [env addObject:@"TU_DARWIN_SERVICE=IOAccelerator"];
    // Nothing on disk from one part may decide what another one draws.
    [env addObject:@"MESA_SHADER_CACHE_DISABLE=true"];
    if (part->debug && *part->debug) [env addObject:[NSString stringWithFormat:@"TU_DEBUG=%s",part->debug]];
    [env addObject:[NSString stringWithFormat:@"SURFACE_NATIVE_SYNC=%d",part->sync]];
    if (part->metal) {
        // A pipeline cache of its own for each part, and for the GPU the driver this app carries.
        [env addObject:[NSString stringWithFormat:@"XNU_CPU_METAL_CACHE_DIR=%@/cache-%s",directory,part->name]];
        if (part->gpu) [env addObject:[NSString stringWithFormat:@"XNU_CPU_METAL_ICD=%@/freedreno_icd.json",directory]];
    }
    char **envp=calloc(env.count+1,sizeof(char *));
    for (NSUInteger i=0;i<env.count;i++) envp[i]=strdup(env[i].UTF8String);
    pid_t pid=0;
    const uint64_t begin=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    int status=0,code=-1,sig=0,late=0;
    stepBegin("part:%s",part->name);
    // The part's standard error goes to a file beside its log, and from there to this process's own.
    NSString *errPath=[logDirectory stringByAppendingFormat:@"/%s.err",part->name];
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions,2,errPath.fileSystemRepresentation,O_WRONLY|O_CREAT|O_TRUNC,0644);
    if (posix_spawn(&pid,args[0],&actions,NULL,(char *const *)args,envp)) pid=0;
    posix_spawn_file_actions_destroy(&actions);
    while (pid) {
        const pid_t done=waitpid(pid,&status,WNOHANG);
        if (done==pid) break;
        if ((clock_gettime_nsec_np(CLOCK_UPTIME_RAW)-begin)/1000000000ull>=seconds && !late) {late=1;kill(pid,SIGKILL);}
        usleep(20000);
    }
    if (pid && WIFEXITED(status)) code=WEXITSTATUS(status);
    if (pid && WIFSIGNALED(status)) sig=WTERMSIG(status);
    // The line that tells a part which only died from one that took the machine with it.
    snprintf(stepNow,sizeof(stepNow),"part:%s",part->name);
    stepEnd(code>=0 ? code:1000+sig);
    NSString *log=[NSString stringWithContentsOfFile:[logDirectory stringByAppendingFormat:@"/%s.log",part->name]
                                            encoding:NSUTF8StringEncoding error:nil] ?: @"";
    NSData *said=[NSData dataWithContentsOfFile:errPath] ?: [NSData data];
    fwrite(said.bytes,1,said.length,stderr);
    return @{@"name":@(part->name),@"debug":@(part->debug ?: ""),@"borrow":@(part->borrow),@"front":frontNotes(said),@"exit":@(code),@"signal":@(sig),@"timeout":@(late),
             @"ms":@((clock_gettime_nsec_np(CLOCK_UPTIME_RAW)-begin)/1000000),@"log":log};
}
// One scene of one part against the CPU's: every pixel.
static NSDictionary *compare(NSString *directory,const char *reference,const char *label,unsigned t,unsigned scene,int metal) {
    NSData *a=[NSData dataWithContentsOfFile:[directory stringByAppendingFormat:@"/%s-%u-%u.raw",reference,t,scene]];
    NSData *b=[NSData dataWithContentsOfFile:[directory stringByAppendingFormat:@"/%s-%u-%u.raw",label,t,scene]];
    const uint32_t w=metal ? metalTargets[t].w:targets[t].w,h=metal ? metalTargets[t].h:targets[t].h;
    NSMutableDictionary *r=[@{@"part":@(label),@"width":@(w),@"height":@(h),@"scene":@(scene),@"pixels":@(w*h)} mutableCopy];
    if (metal) r[@"name"]=@(metalSceneName(scene));
    if (a.length!=w*h*4 || b.length!=w*h*4) {r[@"missing"]=@(a.length!=w*h*4 ? 1:2);return r;}
    const uint8_t *x=a.bytes,*y=b.bytes;
    unsigned different=0,most=0,off1=0,firstAt=0,cpu=0,gpuPixel=0;
    for (unsigned i=0;i<w*h;i++) {
        unsigned worst=0;
        for (unsigned c=0;c<4;c++) {
            const unsigned delta=x[4*i+c]>y[4*i+c] ? x[4*i+c]-y[4*i+c]:y[4*i+c]-x[4*i+c];
            if (worst<delta) worst=delta;
        }
        if (!worst) continue;
        if (!different++) {firstAt=i;memcpy(&cpu,x+4*i,4);memcpy(&gpuPixel,y+4*i,4);}
        off1+=worst==1;
        if (most<worst) most=worst;
    }
    r[@"different"]=@(different);r[@"by_one"]=@(off1);r[@"largest"]=@(most);
    if (different) {
        r[@"first_x"]=@(firstAt%w);r[@"first_y"]=@(firstAt/w);
        r[@"first_cpu"]=[NSString stringWithFormat:@"%08x",cpu];r[@"first_gpu"]=[NSString stringWithFormat:@"%08x",gpuPixel];
    }
    // Scenes 0 to 2 have no arithmetic in them. Blending may round by one code;
    // the Metal scenes of rc13 say for themselves how far a channel may be.
    r[@"pass"]=@(metal ? most<=metalTolerance(scene):scene<3 ? !different:most<=1);
    return r;
}
static NSDictionary *everything(NSString *cpu,NSString *gpuDriver,NSString *only,void (^progress)(NSString *)) {
    NSString *directory=[NSTemporaryDirectory() stringByAppendingFormat:@"SurfaceNative-%d-%llu",getpid(),
                         (unsigned long long)clock_gettime_nsec_np(CLOCK_UPTIME_RAW)];
    [NSFileManager.defaultManager createDirectoryAtPath:directory withIntermediateDirectories:YES attributes:nil error:nil];
    // The run's name, the steps of earlier runs, and a place for the parts'
    // own logs that outlives a reset: beside the steps file.
    snprintf(runId,sizeof(runId),"%08x%08x",arc4random(),arc4random());
    char steps[1024];
    stepsPath(steps,sizeof(steps));
    NSString *beside=[@(steps) stringByDeletingLastPathComponent];
    [NSFileManager.defaultManager createDirectoryAtPath:beside withIntermediateDirectories:YES attributes:nil error:nil];
    stepsLoad();
    logDirectory=[beside stringByAppendingFormat:@"/SurfaceNative-" SURFACE_VERSION "-%s",runId];
    // rc12: where the front end finds the Adreno driver for the Metal parts.
    NSDictionary *icd=@{@"file_format_version":@"1.0.1",@"ICD":@{@"api_version":@"1.4.363",@"library_arch":@"64",@"library_path":gpuDriver}};
    [[NSJSONSerialization dataWithJSONObject:icd options:0 error:nil] writeToFile:[directory stringByAppendingString:@"/freedreno_icd.json"] atomically:YES];
    [NSFileManager.defaultManager createDirectoryAtPath:logDirectory withIntermediateDirectories:YES attributes:nil error:nil];
    NSMutableArray *ran=[NSMutableArray array],*compared=[NSMutableArray array],*resets=[NSMutableArray array],*leftOut=[NSMutableArray array];
    NSMutableArray *skipped=[NSMutableArray array];
    for (unsigned i=0;i<lostCount;i++) [resets addObject:@(lost[i])];
    unsigned passed=0,total=0;
    int rawCode=0,closed=0,protectedStages=0,lateStages=0,kept=0,restored=1;
    NSMutableArray *lentWays=[NSMutableArray array];
    for (unsigned i=0;i<PartCount;i++) {
        const char *name=parts[i].name;
        // The CPU's pictures are always needed, each kind where its GPU parts are asked for.
        if (only && ![only containsString:@(name)] && strcmp(name,"cpu") &&
            !(!strcmp(name,"metal-cpu") && [only containsString:@"metal-"])) continue;
        const int kernel=strcmp(name,"cpu") && strcmp(name,"metal-cpu"),isRaw=!strcmp(name,"raw"),underProtection=!strcmp(name,"gpu-protected");
        const int keeping=!strcmp(name,"gpu-direct-keep"),restoring=!strcmp(name,"restore");
        // The route is tried further only once the raw part came through, and
        // while the GPU service stands. A part that ended a run with the
        // machine, or failed by itself in an earlier run, gives way to the
        // others. Under protection only if protection was switched on.
        const char *why=!kernel || isRaw ? NULL:rawCode ? "raw":closed ? "closed":was("part:%s",name) ? "reset":
                        failedBefore(name) && !restoring ? "failed":underProtection && protectedStages!=0x300 ? "unprotected":
                        keeping && !kept ? "unkept":restoring && restored ? "whole":
                        // Frames are not changed if an earlier run could not change them back.
                        !strcmp(name,"keep") && (was("part:restore") || was("restore:connect") || was("restore:buffers") ||
                                                 was("restore:before") || was("restore:repeat")) ? "reset":
                        // Nothing else is drawn with frames that could not be made whole again.
                        !restoring && !keeping && !restored ? "unrestored":NULL;
        if (why) {
            [leftOut addObject:@{@"name":@(name),@"why":@(why)}];
            continue;
        }
        progress([NSString stringWithFormat:@"%u / %u · %s",i+1,(unsigned)PartCount,name]);
        NSDictionary *r=run(&parts[i],directory,cpu,gpuDriver,parts[i].metal ? 900:i ? 240:180);
        [ran addObject:r];
        const int code=[r[@"exit"] intValue] ?: [r[@"signal"] intValue] ?: [r[@"timeout"] intValue];
        if (isRaw) rawCode=code;
        if (kernel && [r[@"exit"] intValue]==5) closed=1;
        // The kernel's frames keep the cache from the "keep" part until "restore" came through.
        if (!strcmp(name,"keep")) {kept=!code;restored=[r[@"log"] rangeOfString:@"> keep:before"].location==NSNotFound;}
        if (restoring && !code) restored=1;
        // rc14: what the three ways of lending pages gave, word by word.
        if (!strcmp(name,"lent")) for (NSString *line in [r[@"log"] componentsSeparatedByString:@"\n"]) {
            NSRange at=[line rangeOfString:@"RESULT lent "];
            if (at.location==NSNotFound) continue;
            NSMutableDictionary *way=[NSMutableDictionary dictionary];
            for (NSString *field in [[line substringFromIndex:NSMaxRange(at)] componentsSeparatedByString:@" "]) {
                NSArray<NSString *> *kv=[field componentsSeparatedByString:@"="];
                if (kv.count==2 && ![kv[0] isEqual:@"first"]) way[kv[0]]=@(kv[1].intValue);
            }
            [lentWays addObject:way];
        }
        if (!strcmp(name,"protect") || !strcmp(name,"layout") || !strcmp(name,"ccu")) {
            NSRange at=[r[@"log"] rangeOfString:[NSString stringWithFormat:@"RESULT %s stages=",name]];
            const int reached=at.location==NSNotFound ? 0:(int)strtoul([[r[@"log"] substringFromIndex:NSMaxRange(at)] UTF8String],NULL,16);
            if (!strcmp(name,"protect")) protectedStages=reached;
            else lateStages|=reached;
        }
        // rc12: the front end over the CPU against Vulkan over the same CPU: the
        // Metal scenes are the Vulkan scenes, and the front end adds nothing.
        if (!strcmp(name,"metal-cpu") && !code) for (unsigned t=0;t<2;t++) for (unsigned s=0;s<Scenes;s++) {
            NSDictionary *c=compare(directory,"cpu",name,t,s,0);
            [compared addObject:c];
            total++;passed+=[c[@"pass"] boolValue];
        }
        if (!parts[i].gpu) continue;
        const char *reference=parts[i].metal ? "metal-cpu":"cpu";
        char later[64];
        snprintf(later,sizeof(later),"%s-late",name);
        for (unsigned t=0;t<(parts[i].metal ? MetalTargets:2);t++) for (unsigned s=0;s<(parts[i].metal ? MetalScenes:Scenes);s++) {
            if (parts[i].metal && !metalHas(t,s)) continue;
            // The picture as read with the drawing, and as read in a later submission.
            for (int read=0;read<2;read++) {
                NSDictionary *c=compare(directory,reference,read ? later:name,t,s,parts[i].metal);
                // rc13: a scene the CPU's device could not draw is no comparison at all.
                if ([c[@"missing"] intValue]==1) {
                    if (!read) [skipped addObject:@{@"part":@(name),@"target":@(t),@"scene":@(s),@"name":@(metalSceneName(s))}];
                    continue;
                }
                [compared addObject:c];
                total++;passed+=[c[@"pass"] boolValue];
            }
        }
    }
    // rc13: the larger pictures are not kept: only those of 256x256 are looked at afterwards.
    for (NSString *file in [NSFileManager.defaultManager contentsOfDirectoryAtPath:directory error:nil] ?: @[])
        if ([file hasSuffix:@".raw"] && [file rangeOfString:@"-0-"].location==NSNotFound)
            [NSFileManager.defaultManager removeItemAtPath:[directory stringByAppendingPathComponent:file] error:nil];
    stepLine('F',"",0);
    NSString *rawState=rawCode==0 ? @"pass":rawCode==3 ? @"stop":rawCode==5 ? @"closed":@"fail";
    return @{@"version":@(Version),@"run":@(runId),@"raw":rawState,@"parts":ran,@"scenes":compared,@"scenes_passed":@(passed),@"scenes_total":@(total),
             @"directory":directory,@"logs":logDirectory,@"steps":@(steps),@"resets":resets,@"left_out":leftOut,@"protected_stages":@(protectedStages),@"late_stages":@(lateStages),@"not_drawn":skipped,@"lent":lentWays};
}
static NSString *save(NSDictionary *report) {
    NSURL *dir=[[NSFileManager.defaultManager URLsForDirectory:NSLibraryDirectory inDomains:NSUserDomainMask].firstObject
                URLByAppendingPathComponent:@"Logs"];
    [NSFileManager.defaultManager createDirectoryAtURL:dir withIntermediateDirectories:YES attributes:nil error:nil];
    NSString *name=[NSString stringWithFormat:@"SurfaceNative-" SURFACE_VERSION "-%llu.json",(unsigned long long)(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)/1000)];
    NSURL *target=getenv("SURFACE_NATIVE_REPORT") ? [NSURL fileURLWithPath:@(getenv("SURFACE_NATIVE_REPORT"))]:[dir URLByAppendingPathComponent:name];
    NSData *data=[NSJSONSerialization dataWithJSONObject:report options:NSJSONWritingPrettyPrinted|NSJSONWritingSortedKeys error:nil];
    return [data writeToURL:target options:NSDataWritingAtomic error:nil] ? target.path:nil;
}
int main(int argc,char **argv) {
    @autoreleasepool {
        if (argc>=3 && !strcmp(argv[1],"--part")) return child(argc,argv);
        NSString *frameworks=NSBundle.mainBundle.privateFrameworksPath ?: @"";
        NSString *gpuDriver=getenv("SURFACE_NATIVE_GPU") ? @(getenv("SURFACE_NATIVE_GPU")):[frameworks stringByAppendingPathComponent:@"libvulkan_freedreno.dylib"];
        NSString *cpu=getenv("SURFACE_NATIVE_CPU") ? @(getenv("SURFACE_NATIVE_CPU")):
            @"/Library/GPUBundles/XnuCpuMetal.bundle/Contents/Frameworks/libvulkan_lvp.dylib";
        if (argc>=2 && !strcmp(argv[1],"--batch")) {
            // Without a window, for the host: the report's path on standard output.
            NSDictionary *report=everything(cpu,gpuDriver,argc>=3 ? @(argv[2]):nil,^(NSString *s) {fprintf(stderr,"%s\n",s.UTF8String);});
            NSString *path=save(report);
            printf("%s\n",path ? path.UTF8String:"");
            return path ? 0:1;
        }
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        NSWindow *window=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,520,120) styleMask:NSWindowStyleMaskTitled
                                                       backing:NSBackingStoreBuffered defer:NO];
        window.title=@"Surface · 原生路线 " SURFACE_VERSION;
        NSTextField *label=[NSTextField labelWithString:@"正在运行离屏测试，请勿操作，约需几分钟…"];
        label.frame=NSMakeRect(20,40,480,40);
        [window.contentView addSubview:label];
        [window center];
        [window makeKeyAndOrderFront:nil];
        [NSApp activateIgnoringOtherApps:YES];
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
            NSDictionary *report=everything(cpu,gpuDriver,nil,^(NSString *s) {
                dispatch_async(dispatch_get_main_queue(),^{label.stringValue=[@"正在运行离屏测试，请勿操作 · " stringByAppendingString:s];});
            });
            NSString *path=save(report);
            dispatch_async(dispatch_get_main_queue(),^{
                NSAlert *a=[NSAlert new];
                a.messageText=path ? @"离屏测试已结束，结果已保存" : @"离屏测试已结束，但结果没有保存成功";
                NSArray *resets=report[@"resets"];
                NSString *before=resets.count ? [NSString stringWithFormat:@"此前的运行在这些步骤处让机器重启，本次已跳过：%@。",
                                                 [resets componentsJoinedByString:@"、"]]:@"";
                NSString *raw=[report[@"raw"] isEqual:@"pass"] ? @"内核接口检查通过。":[report[@"raw"] isEqual:@"stop"] ?
                    @"内核接口检查已停止：有一步无法跳过。":[report[@"raw"] isEqual:@"closed"] ?
                    @"GPU 服务已经关闭，请重新启动后再试。":@"内核接口检查未通过。";
                a.informativeText=[NSString stringWithFormat:@"%@%@与 CPU 结果一致的场景：%@ / %@。现在可以正常关机，把 T5 接回 Mac。",
                                   before,raw,report[@"scenes_passed"],report[@"scenes_total"]];
                [a runModal];
                [NSApp terminate:nil];
            });
        });
        [NSApp run];
    }
    return 0;
}
