// SPDX-License-Identifier: MIT
// 27.3-0.1.1, SurfacePower.app: what the machine has to be doing for the resets under a full GPU. Opened by hand, nothing starts it.
//
// The case that reset the Surface (27.3-0.0.22 and 27.3-0.1.0: every shader core busy for two seconds, metal-conformance's
// commands.a-dispatch-of-two-seconds) is run again and again in one of several surroundings, one after the other:
//
//   low    the cores held at their lowest level (SurfaceCPU.cpp, "SurfaceCPUHold"), and the GPU full
//   cpu    all cores full, and nothing else
//   disk   all cores full, and the disk that the system runs from read and written as fast as it goes
//   full   all cores full, and the GPU full
//
// Each run is on the disk before it begins (F_FULLFSYNC), in /private/var/tmp/SurfacePower-<version>.log. So a run without an end is
// a reset, and opened again the program goes on with the next surroundings: at most one reset in each. The lines also have what the
// battery gives or takes and the errors and retries of the disks so far. diagnostics/power_report.py reads them.
//
// For a Mac: SurfacePower --run LOG goes through all of it in a few seconds without a window; SurfacePower --next LOG says what is next.
#import <Cocoa/Cocoa.h>
#import <IOKit/IOKitLib.h>
#import <Metal/Metal.h>
#include <arm_neon.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>
#include <unistd.h>
#include "../platform/Version.h"

enum Group {Low, Cpu, Disk, Full, Groups};
static NSString *const names[Groups]={@"low",@"cpu",@"disk",@"full"};
static NSString *const said[Groups]={@"处理器压到最低，GPU 满载",@"只有处理器满载",@"处理器满载，同时读写 T5",@"处理器和 GPU 同时满载"};
static const unsigned wanted[Groups]={6,2,2,6};
static NSString *const LogPath=@"/private/var/tmp/SurfacePower-" SURFACE_VERSION ".log";
static NSString *logName;
static BOOL quick;                      // on a Mac, for the check
static _Atomic unsigned dropped;        // USB devices that went away

static double now(void) {return clock_gettime_nsec_np(CLOCK_UPTIME_RAW)/1e9;}
static void say(NSString *line) {
    const int f=open(logName.fileSystemRepresentation,O_WRONLY|O_APPEND|O_CREAT|O_NOFOLLOW|O_CLOEXEC,0644);
    if (f<0) return;
    NSData *bytes=[[line stringByAppendingString:@"\n"] dataUsingEncoding:NSUTF8StringEncoding];
    if (write(f,bytes.bytes,bytes.length)==(ssize_t)bytes.length) (void)fcntl(f,F_FULLFSYNC);
    close(f);
}

// What the log says has been done. A run that was begun and neither ended nor was stopped by the user: a reset.
static enum Group next(NSString *log,unsigned done[Groups],unsigned resets[Groups],unsigned *number) {
    for (unsigned g=0;g<Groups;g++) done[g]=resets[g]=0;
    int open=-1;
    *number=0;
    for (NSString *line in [log componentsSeparatedByString:@"\n"]) {
        NSArray<NSString *> *words=[line componentsSeparatedByString:@" "];
        const BOOL begins=[words[0] isEqualToString:@"begin"],ends=[words[0] isEqualToString:@"end"];
        if ([words[0] isEqualToString:@"stopped"]) {open=-1;continue;}
        if ((!begins && !ends) || words.count<3) continue;
        for (int g=0;g<Groups;g++) if ([words[2] isEqualToString:[@"group=" stringByAppendingString:names[g]]]) {
            if (begins) {if (open>=0) ++resets[open];open=g;++*number;}
            else if (open==g) {++done[g];open=-1;}
        }
    }
    if (open>=0) ++resets[open];
    for (int g=0;g<Groups;g++) if (!resets[g] && done[g]<wanted[g]) return g;
    return Groups;
}

// The battery's percentage, millivolts and milliamperes (less than 0: it gives).
static NSString *battery(void) {
    const io_service_t s=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("AppleSmartBattery"));
    if (!s) return @"none";
    long long v[3]={0,0,0};
    CFStringRef keys[3]={CFSTR("CurrentCapacity"),CFSTR("Voltage"),CFSTR("InstantAmperage")};
    for (int i=0;i<3;i++) {
        CFTypeRef n=IORegistryEntryCreateCFProperty(s,keys[i],NULL,0);
        if (n && CFGetTypeID(n)==CFNumberGetTypeID()) CFNumberGetValue(n,kCFNumberLongLongType,&v[i]);
        if (n) CFRelease(n);
    }
    IOObjectRelease(s);
    return [NSString stringWithFormat:@"%lld,%lld,%lld",v[0],v[1],v[2]];
}
// Of all disks together: MiB read and written, errors and retries of both.
static NSString *disks(void) {
    io_iterator_t all=0;
    long long sum[6]={0};
    NSString *const keys[6]={@"Bytes (Read)",@"Bytes (Write)",@"Errors (Read)",@"Errors (Write)",@"Retries (Read)",@"Retries (Write)"};
    if (IOServiceGetMatchingServices(kIOMainPortDefault,IOServiceMatching("IOBlockStorageDriver"),&all)) return @"none";
    for (io_service_t s;(s=IOIteratorNext(all));IOObjectRelease(s)) {
        NSDictionary *d=CFBridgingRelease(IORegistryEntryCreateCFProperty(s,CFSTR("Statistics"),NULL,0));
        if ([d isKindOfClass:NSDictionary.class]) for (int i=0;i<6;i++) sum[i]+=[d[keys[i]] longLongValue];
    }
    IOObjectRelease(all);
    return [NSString stringWithFormat:@"%lld,%lld,%lld,%lld,%lld,%lld",sum[0]>>20,sum[1]>>20,sum[2],sum[3],sum[4],sum[5]];
}
static void usbGone(void *context,io_iterator_t all) {
    (void)context;
    for (io_service_t s;(s=IOIteratorNext(all));IOObjectRelease(s)) atomic_fetch_add(&dropped,1);
}

// The kernel holds the cores for twenty seconds at most.
static BOOL hold(unsigned mhz) {
    const io_service_t s=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("SurfaceCPU"));
    if (!s) return NO;
    const kern_return_t rc=IORegistryEntrySetCFProperties(s,(__bridge CFTypeRef)@{@"SurfaceCPUHold":@(mhz)});
    IOObjectRelease(s);
    return rc==KERN_SUCCESS;
}
// The clock of the core this happens to run on: additions that wait for each other take one cycle each.
static unsigned clockMHz(void) {
    double best=1;
    for (int i=0;i<5;i++) {
        uint64_t n=250000,x=0;
        const double begin=now();
        __asm__ volatile("1:\n add %0,%0,%1\n add %0,%0,%1\n add %0,%0,%1\n add %0,%0,%1\n add %0,%0,%1\n add %0,%0,%1\n add %0,%0,%1\n add %0,%0,%1\n"
                         "subs %1,%1,#1\n b.ne 1b\n":"+r"(x),"+r"(n)::"cc");
        const double took=now()-begin;
        if (took<best) best=took;
    }
    return (unsigned)(250000*8/best/1e6);
}

// All cores with the widest arithmetic they have.
static _Atomic BOOL spin;
static _Atomic uint64_t turns;
static void *burn(void *unused) {
    (void)unused;
    float32x4_t v[16];
    for (int i=0;i<16;i++) v[i]=vdupq_n_f32(1.0f+i*0.001f);
    const float32x4_t a=vdupq_n_f32(0.999f),b=vdupq_n_f32(0.001f);
    while (atomic_load_explicit(&spin,memory_order_relaxed)) {
        for (int k=0;k<2000;k++) for (int i=0;i<16;i++) v[i]=vfmaq_f32(b,v[i],a);
        atomic_fetch_add_explicit(&turns,1,memory_order_relaxed);
    }
    float sum=0;
    for (int i=0;i<16;i++) sum+=vaddvq_f32(v[i]);
    return sum==12345 ? (void *)1:NULL;
}
static unsigned startCores(pthread_t *threads,unsigned most) {
    unsigned n=(unsigned)NSProcessInfo.processInfo.activeProcessorCount,made=0;
    if (n>most) n=most;
    atomic_store(&spin,YES);
    pthread_attr_t how;
    pthread_attr_init(&how);
    pthread_attr_set_qos_class_np(&how,QOS_CLASS_USER_INITIATED,0);
    for (;made<n && !pthread_create(&threads[made],&how,burn,NULL);made++) {}
    pthread_attr_destroy(&how);
    return made;
}

// The shader and the measure of metal-conformance (yzddmr6/TurnipMetal, tests/conformance/cases/CommandBuffers.mm, spin()).
@interface Load : NSObject
@property (strong) id<MTLCommandQueue> queue;
@property (strong) id<MTLComputePipelineState> state;
@property (strong) id<MTLBuffer> words;
@property uint32_t rounds;
@end
@implementation Load
- (BOOL)prepare {
    id<MTLDevice> device=MTLCreateSystemDefaultDevice();
    NSError *error=nil;
    id<MTLLibrary> library=[device newLibraryWithSource:@"kernel void run(device uint *words [[buffer(0)]], constant uint &rounds [[buffer(1)]], uint at [[thread_position_in_grid]]) {"
        "uint value = at; for (uint i = 0; i < rounds; i++) value = value * 1664525 + 1013904223; words[at % 4096] = value; }" options:nil error:&error];
    id<MTLFunction> function=[library newFunctionWithName:@"run"];
    if (!function) return NO;
    self.state=[device newComputePipelineStateWithFunction:function error:&error];
    self.queue=[device newCommandQueue];
    self.words=[device newBufferWithLength:4096*4 options:MTLResourceStorageModeShared];
    return self.state && self.queue && self.words;
}
// Seconds on the GPU, less than 0: an error.
- (double)run:(uint32_t)count threads:(NSUInteger)threads {
    id<MTLCommandBuffer> commands=[self.queue commandBuffer];
    id<MTLComputeCommandEncoder> encoder=[commands computeCommandEncoder];
    [encoder setComputePipelineState:self.state];
    [encoder setBuffer:self.words offset:0 atIndex:0];
    [encoder setBytes:&count length:4 atIndex:1];
    [encoder dispatchThreads:MTLSizeMake(threads,1,1) threadsPerThreadgroup:MTLSizeMake(64,1,1)];
    [encoder endEncoding];
    [commands commit];
    [commands waitUntilCompleted];
    return commands.status==MTLCommandBufferStatusCompleted ? commands.GPUEndTime-commands.GPUStartTime:-1;
}
// TWO seconds of every shader core.
- (double)full {
    for (uint32_t trial=1<<14;!self.rounds && trial<1u<<28;trial*=4) {
        const double seconds=[self run:trial threads:4096];
        if (seconds<0) return -1;
        if (seconds>0.05) self.rounds=(uint32_t)MIN(trial*0.01/seconds,1e9);
    }
    return self.rounds ? [self run:self.rounds threads:4096*(quick ? 10:200)]:-1;
}
@end

// Writes, reads back and compares; in passes until SECONDS are over. MiB, and how many of them came back different, -1 an error.
static NSString *useDisk(double seconds) {
    NSString *file=quick ? [logName stringByAppendingString:@".data"]:@"/private/var/tmp/SurfacePower.data";
    const size_t chunk=4<<20;
    const unsigned chunks=quick ? 4:128;
    uint64_t *out=NULL,*in=NULL;
    long long moved=0,bad=0;
    if (posix_memalign((void **)&out,16384,chunk) || posix_memalign((void **)&in,16384,chunk)) return @"0,-1";
    const double begin=now();
    do {
        const int f=open(file.fileSystemRepresentation,O_RDWR|O_CREAT|O_TRUNC|O_NOFOLLOW|O_CLOEXEC,0600);
        if (f<0) {bad=-1;break;}
        (void)fcntl(f,F_NOCACHE,1);
        for (unsigned i=0;i<chunks && bad>=0;i++) {
            for (size_t k=0;k<chunk/8;k++) out[k]=(k+1)*0x9e3779b97f4a7c15ull+i;
            if (pwrite(f,out,chunk,(off_t)i*chunk)!=(ssize_t)chunk) bad=-1;
        }
        if (fcntl(f,F_FULLFSYNC)) bad=-1;
        for (unsigned i=0;i<chunks && bad>=0;i++) {
            if (pread(f,in,chunk,(off_t)i*chunk)!=(ssize_t)chunk) {bad=-1;break;}
            for (size_t k=0;k<chunk/8;k++) if (in[k]!=(k+1)*0x9e3779b97f4a7c15ull+i) {bad+=4;break;}
            moved+=8;
        }
        close(f);
    } while (bad>=0 && now()-begin<seconds);
    unlink(file.fileSystemRepresentation);
    free(out);free(in);
    return [NSString stringWithFormat:@"%lld,%lld",moved,bad];
}

static void one(enum Group g,unsigned number,Load *load) {
    say([NSString stringWithFormat:@"begin n=%u group=%@ at=%.1f battery=%@ disks=%@ usbgone=%u",number,names[g],now(),battery(),disks(),atomic_load(&dropped)]);
    const double begin=now();
    pthread_t threads[64];
    unsigned made=0;
    BOOL held=NO;
    atomic_store(&turns,0);
    if (g==Low) held=hold(1000);
    else made=startCores(threads,64);
    usleep(quick ? 50000:1000000);                       // the clocks follow within a few hundredths of a second
    unsigned mhz=clockMHz();
    const unsigned again=clockMHz();
    if (again>mhz) mhz=again;
    double gpu=0;
    NSString *file=@"none";
    if (g==Low || g==Full) gpu=[load full];
    else if (g==Disk) file=useDisk(quick ? 0:10);
    else usleep(quick ? 50000:3000000);
    const double took=now()-begin;
    atomic_store(&spin,NO);
    for (unsigned i=0;i<made;i++) pthread_join(threads[i],NULL);
    if (g==Low) (void)hold(0);
    say([NSString stringWithFormat:@"end n=%u group=%@ at=%.1f held=%d mhz=%u cores=%u turns=%.0f gpu=%.3f rounds=%u file=%@ battery=%@ disks=%@ usbgone=%u",number,names[g],now(),
         held,mhz,made,atomic_load(&turns)/took,gpu,load.rounds,file,battery(),disks(),atomic_load(&dropped)]);
}

@interface Tool : NSObject <NSApplicationDelegate,NSWindowDelegate>
@property (strong) NSWindow *window;
@property (strong) NSTextField *text;
@property (strong) NSButton *button;
@property (strong) Load *load;
@property BOOL running;
@end
@implementation Tool
- (NSString *)progress:(enum Group *)group number:(unsigned *)number {
    NSString *log=[NSString stringWithContentsOfFile:logName encoding:NSUTF8StringEncoding error:nil] ?: @"";
    unsigned done[Groups],resets[Groups];
    *group=next(log,done,resets,number);
    NSMutableString *s=[NSMutableString string];
    for (int g=0;g<Groups;g++) [s appendFormat:@"%@  %@：完成 %u / %u%@\n",g==(int)*group ? @"▶":@"　",said[g],done[g],wanted[g],resets[g] ? @"，这一组发生过重启":@""];
    return s;
}
- (void)show:(NSString *)extra {
    enum Group group;
    unsigned number;
    NSString *table=[self progress:&group number:&number];
    self.text.stringValue=[NSString stringWithFormat:@"%@\n%@",table,extra ?: @""];
}
- (void)applicationDidFinishLaunching:(NSNotification *)note {
    (void)note;
    self.window=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,760,330) styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable
                                              backing:NSBackingStoreBuffered defer:NO];
    self.window.title=@"SurfacePower " SURFACE_VERSION;
    self.window.releasedWhenClosed=NO;
    self.window.delegate=self;
    self.text=[NSTextField wrappingLabelWithString:@""];
    self.text.font=[NSFont systemFontOfSize:15];
    self.text.frame=NSMakeRect(24,70,712,240);
    self.button=[NSButton buttonWithTitle:@"开始" target:self action:@selector(begin)];
    self.button.frame=NSMakeRect(620,20,116,34);
    [self.window.contentView addSubview:self.text];
    [self.window.contentView addSubview:self.button];
    [self.window center];
    [self.window makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
    enum Group group;
    unsigned number;
    (void)[self progress:&group number:&number];
    if (group==Groups) {self.button.hidden=YES;[self show:@"全部测完了。请从菜单正常关机，把 T5 接回 Mac。"];}
    else [self show:@"大约要 2 分钟。中途可能黑屏重启，这是测试的一部分：重启后再打开一次，会接着测下一组。\n请先保存其他工作，接好电源，然后按“开始”。"];
}
- (void)begin {
    self.running=YES;
    self.button.enabled=NO;
    [self show:@"正在测试，请不要操作电脑……"];
    [NSThread detachNewThreadWithBlock:^{
        Load *load=[Load new];
        say([NSString stringWithFormat:@"== SurfacePower " SURFACE_VERSION " at %@, uptime %.1f",[NSDate date],now()]);
        const BOOL ready=[load prepare];
        if (!ready) say(@"== no GPU");
        enum Group group=Groups;
        while (ready) {
            unsigned number;
            (void)[self progress:&group number:&number];
            if (group==Groups || !self.running) break;
            dispatch_async(dispatch_get_main_queue(),^{[self show:atomic_load(&dropped) ? @"有 USB 设备断开过！正在测试……":@"正在测试，请不要操作电脑……"];});
            one(group,number+1,load);
            usleep(2000000);
        }
        dispatch_async(dispatch_get_main_queue(),^{
            self.running=NO;
            self.button.hidden=YES;
            [self show:!ready ? @"GPU 没有准备好，没有开始测试。请过一会儿再打开一次。":@"全部测完了。请从菜单正常关机，把 T5 接回 Mac。"];
        });
    }];
}
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)sender {(void)sender;return YES;}
- (void)applicationWillTerminate:(NSNotification *)note {(void)note;if (self.running) say(@"stopped");}
@end

int main(int argc,char **argv) {
    @autoreleasepool {
        logName=argc>2 ? @(argv[2]):LogPath;
        if (argc==3 && !strcmp(argv[1],"--next")) {
            unsigned done[Groups],resets[Groups],number;
            const enum Group g=next([NSString stringWithContentsOfFile:logName encoding:NSUTF8StringEncoding error:nil] ?: @"",done,resets,&number);
            printf("%s %u\n",g==Groups ? "done":names[g].UTF8String,number);
            return 0;
        }
        if (argc==3 && !strcmp(argv[1],"--run")) {
            quick=YES;
            Load *load=[Load new];
            if (![load prepare]) return 1;
            for (;;) {
                unsigned done[Groups],resets[Groups],number;
                const enum Group g=next([NSString stringWithContentsOfFile:logName encoding:NSUTF8StringEncoding error:nil] ?: @"",done,resets,&number);
                if (g==Groups) return 0;
                one(g,number+1,load);
            }
        }
        IONotificationPortRef port=IONotificationPortCreate(kIOMainPortDefault);
        CFRunLoopAddSource(CFRunLoopGetMain(),IONotificationPortGetRunLoopSource(port),kCFRunLoopCommonModes);
        io_iterator_t gone=0;
        if (!IOServiceAddMatchingNotification(port,kIOTerminatedNotification,IOServiceMatching("IOUSBHostDevice"),usbGone,NULL,&gone))
            for (io_service_t s;(s=IOIteratorNext(gone));) IOObjectRelease(s);       // armed; nothing has gone yet
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        static Tool *tool;
        tool=[Tool new];
        NSApp.delegate=tool;
        [NSApp run];
    }
    return 0;
}
