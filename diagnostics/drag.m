// SPDX-License-Identifier: BSD-2-Clause-Patent
// Reuse the native AppKit window, trajectory and timing from Guoguang
// eaa3489. The driver (drivers/gpu/FrameClient.h) timestamps confirmed main flips on the same uptime clock.
// clang -O2 -Wall -fobjc-arc -framework Cocoa -framework IOKit -framework CoreVideo -framework QuartzCore drag.m -o SurfaceDrag
#define main native_drag_upstream_main
#include "frame-pacing/native_window_drag.m"
#undef main
#include "../platform/Version.h"
#import <IOKit/IOKitLib.h>

static uint64_t usec(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW)/1000; }
// 27.3-0.9.15: open --env SURFACE_DRAG_SYNC=link moves the window halfway between two refreshes, by the system's own call for each of them. The timer goes
// by 120 Hz exactly, and since 27.3-0.9.13 the system by the panel's 119.73: every 3.7 s the timer meets the moment at which WindowServer looks where the
// window is, and a few pictures come out the same. That is the test's doing, not the system's.
static BOOL byLink(void) { const char *how=getenv("SURFACE_DRAG_SYNC"); return how && !strcmp(how,"link"); }

@interface SurfaceDrag : DragBenchController
@property io_connect_t port;
@property unsigned sequence, misses;
@property uint64_t begin, end, manual, releaseTime, pollUs, pollMax;
@property unsigned polls;
@property (strong) NSView *stripes;
@property NSPoint previous;
@property (strong) NSMutableArray *moves, *flips;
@property (strong) NSTimer *poll;
@property (strong) NSWindow *backdrop;
@property BOOL ready, initiallyActive;
@end

@implementation SurfaceDrag
- (BOOL)readSequence:(uint64_t)seq into:(uint64_t *)reply {
    uint32_t n=5;
    return IOConnectCallScalarMethod(self.port,33,&seq,1,reply,&n)==KERN_SUCCESS && n==5;
}
- (void)readFrames {
    uint64_t r[5]={0};
    if (![self readSequence:0 into:r]) {self.misses++;return;}
    unsigned head=(unsigned)r[0];
    if (head<self.sequence || head-self.sequence>128) {
        self.misses++;
        self.sequence=head>128 ? head-128:0;
    }
    while (self.sequence<head) {
        unsigned n=++self.sequence;
        if (![self readSequence:n into:r] || r[1]!=n) {self.misses++;continue;}
        // The driver timestamps wrap at 2^32 microseconds. Expand relative
        // to the same monotonic uptime, never to wall-clock time.
        uint64_t t=usec(),confirm=t-(uint32_t)(t-r[2]);
        uint32_t duration=(uint32_t)r[2]-(uint32_t)(r[2]>>32);
        if (t-confirm>10000000 || duration>10000000) {self.misses++;continue;}
        [self.flips addObject:@[@(n),@(confirm-duration),@(confirm),
                               @((unsigned)r[3]),@(r[3]>>32),@(r[4])]];
    }
}
- (void)collect {
    uint64_t t=usec();
    [self readFrames];
    uint64_t elapsed=usec()-t;
    self.polls++;
    self.pollUs+=elapsed;
    self.pollMax=MAX(self.pollMax,elapsed);
}
- (void)save {
    [self collect];
    NSDictionary *d=@{@"version":@(SURFACE_REVISION),@"hz":@(self.hz),@"start":@(self.begin),@"end":@(self.end),
        @"manual":@(self.manual),@"release":@(self.releaseTime),@"misses":@(self.misses),
        @"moves":self.moves,@"frames":self.flips,
        @"polls":@(self.polls),@"poll_us":@(self.pollUs),@"max_poll_us":@(self.pollMax),
        @"display_hz":@(self.targetScreen.maximumFramesPerSecond),
        @"screen_pt":@[@(self.targetScreen.frame.size.width),@(self.targetScreen.frame.size.height)],
        @"scale":@(self.targetScreen.backingScaleFactor),
        @"window_pt":@[@(self.window.frame.size.width),@(self.window.frame.size.height)],
        @"motion":byLink() ? @"native-eaa3489-link-v1":@"native-eaa3489-timer-v1",@"initially_active":@(self.initiallyActive)};
    NSURL *dir=[[[NSFileManager defaultManager] URLsForDirectory:NSLibraryDirectory
        inDomains:NSUserDomainMask].firstObject URLByAppendingPathComponent:@"Logs"];
    NSString *name=[NSString stringWithFormat:@"SurfaceDrag-" SURFACE_VERSION "-%llu.json",(unsigned long long)self.begin];
    NSURL *target=[dir URLByAppendingPathComponent:name];
    NSError *error=nil;
    NSData *data=[NSJSONSerialization dataWithJSONObject:d options:0 error:&error];
    if (![NSFileManager.defaultManager createDirectoryAtURL:dir withIntermediateDirectories:YES
         attributes:nil error:&error] || ![data writeToURL:target options:NSDataWritingWithoutOverwriting error:&error]) {
        fprintf(stderr,"SurfaceDrag: failed to save log (%ld)\n",(long)error.code);
    } else {
        printf("SurfaceDrag: ~/Library/Logs/%s\n",name.UTF8String);
    }
    [self.poll invalidate];
    IOServiceClose(self.port);
    [NSApp terminate:nil];
}
- (void)tick {
    [self collect];
    uint64_t now=usec();
    if (!self.ready && now>=self.begin+15000000) [self stopAndExitWithElapsed:15];
    if (!self.ready) return;
    if (self.manual && !self.releaseTime && !(NSEvent.pressedMouseButtons&1)) self.releaseTime=now;
    // Nobody is there to drag the window by hand: open --env SURFACE_DRAG_AUTO=1.
    const uint64_t patience=getenv("SURFACE_DRAG_AUTO") ? 500000 : 60000000;
    if ((self.releaseTime && now-self.releaseTime>=2000000) || now-self.end>=patience) [self save];
}
- (void)step {
    // Move only the controlled background before timing. A frozen blur
    // can look correct on a still background. Never read the user's screen.
    uint64_t now=usec();
    if (now<self.begin) {
        CGFloat w=self.backdrop.frame.size.width/16;
        [self.stripes setFrameOrigin:NSMakePoint(-w*(1+cos((self.begin-now)*0.000004)),0)];
        return;
    }
    if (self.stripes) {
        [self.stripes setFrameOrigin:NSZeroPoint];
        self.stripes=nil;
    }
    [super step];
}
- (void)moved:(NSNotification *)note {
    NSPoint pos=self.window.frame.origin;
    if (NSEqualPoints(pos,self.previous)) return;
    self.previous=pos;
    uint64_t t=usec();
    if (self.ready && !self.manual && (NSEvent.pressedMouseButtons&1)) self.manual=t;
    // Only this test window's changes are recorded. No coordinates, frame
    // samples, screen captures, key events or global input hooks.
    [self.moves addObject:@(t)];
}
- (void)stopAndExitWithElapsed:(double)elapsed {
    if (self.ready) return;
    self.ready=YES;
    self.end=self.begin+15000000;
    atomic_store(&_stopping,true);
    if (self.timer) dispatch_source_cancel(self.timer);
    [self.caDisplayLink invalidate];
    self.window.title=@"请按住标题栏往返拖动约 15 秒，然后松手";
    self.label.stringValue=@"往返拖动约 15 秒，松手后自动保存";
    [self.window makeKeyAndOrderFront:nil];
}
- (void)onCADisplayLink:(CADisplayLink *)link {
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,(int64_t)((link.targetTimestamp-link.timestamp)*NSEC_PER_SEC/2)),dispatch_get_main_queue(),^{
        if (!self.ready) [super onCADisplayLink:link];
    });
}
- (BOOL)launch {
    io_service_t provider=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("XnuCpuMetalAccelerator"));
    if (!provider) return NO;
    io_connect_t port=0;
    kern_return_t rc=IOServiceOpen(provider,mach_task_self(),0x4d37,&port);
    IOObjectRelease(provider);
    if (rc!=KERN_SUCCESS) return NO;
    self.port=port;
    uint32_t n=1;
    uint64_t active=0,r[5]={0};
    if (IOConnectCallScalarMethod(port,0,NULL,0,&active,&n)!=KERN_SUCCESS || n!=1 ||
        ![self readSequence:0 into:r]) {IOServiceClose(port);return NO;}
    self.initiallyActive=active==1;
    self.sequence=(unsigned)r[0];
    self.flips=[NSMutableArray array];self.moves=[NSMutableArray array];
    self.targetScreen=NSScreen.mainScreen;
    self.backdrop=[[NSWindow alloc] initWithContentRect:self.targetScreen.visibleFrame
        styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
    self.backdrop.ignoresMouseEvents=YES;
    CGFloat w=self.backdrop.frame.size.width/16;
    self.stripes=[[NSView alloc] initWithFrame:NSMakeRect(0,0,w*18,self.backdrop.frame.size.height)];
    [self.backdrop.contentView addSubview:self.stripes];
    for (int i=0;i<18;i++) {
        NSView *v=[[NSView alloc] initWithFrame:NSMakeRect(w*i,0,w+1,self.backdrop.frame.size.height)];
        v.wantsLayer=YES;
        v.layer.backgroundColor=(i%2 ? NSColor.darkGrayColor:NSColor.lightGrayColor).CGColor;
        [self.stripes addSubview:v];
    }
    [self.backdrop orderFront:nil];
    // 27.3-0.0.2: the window moves as often as the panel shows, 60 or 120 times a second.
    [self startWithSyncMode:(byLink() ? SyncModeCADisplayLink:SyncModeTimer) hz:(self.targetScreen.maximumFramesPerSecond>=100 ? 120:60) seconds:15 updateLabel:NO];
    self.label.stringValue=@"自动移动 15 秒，随后请手动拖动";
    self.window.title=@"Surface · WindowServer " SURFACE_VERSION;
    self.window.styleMask&=~NSWindowStyleMaskResizable;
    self.previous=self.window.frame.origin;
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(moved:)
        name:NSWindowDidMoveNotification object:self.window];
    self.startNs+=3000000000ULL;
    self.begin=self.startNs/1000;
    self.poll=[NSTimer timerWithTimeInterval:0.1 target:self selector:@selector(tick) userInfo:nil repeats:YES];
    [NSRunLoop.mainRunLoop addTimer:self.poll forMode:NSRunLoopCommonModes];
    return YES;
}
@end
#ifndef SURFACE_DRAG_MAIN      // tests/drag_open.m brings its own
#define SURFACE_DRAG_MAIN main
#endif
int SURFACE_DRAG_MAIN(void) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        SurfaceDrag *d=[SurfaceDrag new];
        if (![d launch]) {
            NSAlert *a=[NSAlert new];
            a.messageText=@"无法读取 Surface " SURFACE_VERSION " 的翻页日志";
            a.informativeText=@"请确认已从 " SURFACE_VERSION " 桌面启动。本次未记录测试结果。";
            [a runModal];
            return 2;
        }
        [NSApp run];
    }
    return 0;
}
