// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// rc24. SurfaceDrag itself, opened on this Mac against the driver's own code
// (drag_broker.cpp): from rc15 to rc23 it could not open on the Surface and
// no check here had ever tried. Its windows show for about four seconds.
#import <Cocoa/Cocoa.h>
#import <IOKit/IOKitLib.h>
int drag_connect(void);
int drag_call(unsigned selector,const uint64_t *in,unsigned count,uint64_t *out,unsigned *room);
unsigned drag_refused(void);
static io_service_t matched(mach_port_t port,CFDictionaryRef what) {
    NSString *name=((__bridge NSDictionary *)what)[@"IOProviderClass"];
    const BOOL ours=[name isEqualToString:@"XnuCpuMetalAccelerator"];
    CFRelease(what);
    return ours ? 0x5d:0;
}
static kern_return_t opened(io_service_t service,task_t task,uint32_t type,io_connect_t *port) {
    if (service!=0x5d || type!=0x4d37 || drag_connect()) return kIOReturnUnsupported;
    *port=0x77;
    return KERN_SUCCESS;
}
static kern_return_t called(io_connect_t port,uint32_t selector,const uint64_t *in,uint32_t count,uint64_t *out,uint32_t *room) {
    return port==0x77 ? drag_call(selector,in,count,out,room):kIOReturnNotOpen;
}
static kern_return_t closed(io_connect_t port) {return port==0x77 ? KERN_SUCCESS:kIOReturnNotOpen;}
#define IOServiceGetMatchingService matched
#define IOServiceOpen opened
#define IOConnectCallScalarMethod called
#define IOServiceClose closed
#define IOObjectRelease(object) ((void)(object))
#define SURFACE_DRAG_MAIN surface_drag_main
#include "../../diagnostics/drag.m"
int main(void) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
        SurfaceDrag *d=[SurfaceDrag new];
        if (![d launch]) {fprintf(stderr,"FAIL SurfaceDrag did not open\n");return 1;}
        if (drag_refused()!=62) {fprintf(stderr,"FAIL the interface is not for reading alone\n");return 1;}
        // Saved early, with the times the report expects of a whole run.
        [NSTimer scheduledTimerWithTimeInterval:4 repeats:NO block:^(NSTimer *t) {
            const unsigned flips=(unsigned)d.flips.count,misses=d.misses;
            printf("%s SurfaceDrag open: %u flips read, %u misses, %u moves\n",
                   flips>150 && !misses && d.moves.count ? "PASS":"FAIL",flips,misses,(unsigned)d.moves.count);
            fflush(stdout);
            d.end=d.begin+15000000;
            [d save];
        }];
        [NSApp run];
    }
    return 0;
}
