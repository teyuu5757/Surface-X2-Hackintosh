// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// varyshow HZ [SECONDS, 30] [grey]: a small window in which a bar moves with HZ pictures in a second, for varypower.sh and for the eye. The bar is where it
// has to be at the time of each picture, so an uneven pace is seen as a jerk. GREY: half of the window is an even dark grey, in which a flicker shows first.
// clang -fobjc-arc -O1 varyshow.m -framework AppKit -framework QuartzCore -o varyshow
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
@interface Show : NSObject { @public CALayer *bar; double hz, began; long last; CGFloat way; } @end
@implementation Show
- (void)beat:(CADisplayLink *)link {
    if (!began) began = link.targetTimestamp;
    const long n = (long)((link.targetTimestamp - began) * hz + 1e-3);
    if (n == last) return;
    last = n;
    [CATransaction begin]; CATransaction.disableActions = YES;
    bar.position = CGPointMake(fmod(n / hz * 240, way), bar.position.y);
    [CATransaction commit];
}
@end
int main(int c, char **v) { @autoreleasepool {
    const double hz = c > 1 ? atof(v[1]) : 60, seconds = c > 2 ? atof(v[2]) : 30;
    if (hz < 1 || hz > 240) return 2;
    [NSApplication sharedApplication].activationPolicy = NSApplicationActivationPolicyAccessory;
    NSWindow *w = [[NSWindow alloc] initWithContentRect:NSMakeRect(200, 200, 720, 360) styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
    w.level = NSFloatingWindowLevel; w.backgroundColor = NSColor.blackColor; w.ignoresMouseEvents = YES;
    NSView *view = w.contentView; view.wantsLayer = YES;
    Show *s = [Show new]; s->hz = hz; s->last = -1; s->way = 720;
    if (c > 3) { CALayer *g = [CALayer layer]; g.frame = CGRectMake(0, 180, 720, 180); g.backgroundColor = [NSColor colorWithSRGBRed:.12 green:.12 blue:.12 alpha:1].CGColor; [view.layer addSublayer:g]; }
    s->bar = [CALayer layer]; s->bar.bounds = CGRectMake(0, 0, 24, 140); s->bar.position = CGPointMake(0, 90); s->bar.backgroundColor = NSColor.whiteColor.CGColor; [view.layer addSublayer:s->bar];
    [w orderFrontRegardless];
    CADisplayLink *link = [view displayLinkWithTarget:s selector:@selector(beat:)];
    [link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(seconds * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{ [NSApp terminate:nil]; });
    [NSApp run];
} return 0; }
