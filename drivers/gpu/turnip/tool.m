// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// SurfaceTurnip.app, for the device rounds of TurnipMetal's kernel core under the Surface's GPU (SurfaceTurnip.h). Opened by hand,
// nothing starts it. It runs upstream's programs from its Resources on the system's own device:
// metal-conformance, then one section of metal-bench. Every line they print goes to
// /private/var/tmp/SurfaceTurnip-<version>.log and is on the disk before the next one is read, so a reset loses one case at most.
//
// For the check on a Mac, without a window or a question: SurfaceTurnip --run LOG DRIVER [CASE...] runs the same steps with that
// driver bundle ("-": the system's own device) and writes to LOG.
#import <Cocoa/Cocoa.h>
#import <IOKit/IOKitLib.h>
#include <fcntl.h>
#include <unistd.h>

#if !defined(SURFACE_VERSION) || !defined(SURFACE_DRIVER_ID)
#error the version is given by build.py
#endif

enum { TurnipOpenType = 0x41330002 };   // gpu_abi.h of TurnipMetal: GpuOpenType with GpuAbiVersion 2
// Since 27.3-0.0.20 the system's own device is TurnipMetal's: Metal loads its bundle from /Library/GPUBundles into every program that
// asks for a device, these included. The compiler service's sandbox maps code from /System/Library alone (com.apple.mtlcompilerservice.sb),
// so the same bundle is in /System/Library/Caches for it, on the Data volume (patches/0007). Until 27.3-0.0.19 it was only there, and the
// programs were told to load it.
static NSString *const Places[] = {@"/Library/GPUBundles/SurfaceTurnip_" SURFACE_DRIVER_ID ".bundle", @"/System/Library/Caches/SurfaceTurnip_" SURFACE_DRIVER_ID ".bundle"};
static NSString *const LogPath = @"/private/var/tmp/SurfaceTurnip-" SURFACE_VERSION ".log";

static int logFile = -1;

static void say(NSString *line) {
    if (logFile < 0) return;
    NSData *bytes = [[line stringByAppendingString:@"\n"] dataUsingEncoding:NSUTF8StringEncoding];
    if (write(logFile, bytes.bytes, bytes.length) == (ssize_t)bytes.length) (void)fcntl(logFile, F_FULLFSYNC);
}

// The GPU's service makes a connection of TurnipMetal's kind only while the core runs.
static kern_return_t routeAnswer(io_service_t accelerator) {
    io_connect_t connection = 0;
    const kern_return_t answer = IOServiceOpen(accelerator, mach_task_self(), TurnipOpenType, &connection);
    if (!answer) IOServiceClose(connection);
    return answer;
}

@interface Tool : NSObject <NSApplicationDelegate>
@end

@implementation Tool {
    NSWindow *window;
    NSTextField *text;
    NSMutableData *pending;
    NSArray<NSArray *> *steps;
    NSUInteger step, passed, failed, lines;
    NSString *last;
}

- (void)show {
    if (!text) return;
    text.stringValue = [NSString stringWithFormat:@"GPU 新路线测试（%s）\n\n%@\n\n通过 %lu，失败 %lu\n%@\n\n记录在 %@",
        SURFACE_VERSION, step < steps.count ? [NSString stringWithFormat:@"正在运行：%@（第 %lu 步，共 %lu 步）", steps[step][0], step + 1, steps.count]
                                            : @"全部结束，现在可以关机。",
        (unsigned long)passed, (unsigned long)failed, last ?: @"", LogPath];
}

- (void)took:(NSString *)line {
    say(line);
    ++lines;
    if ([line hasPrefix:@"PASS "]) ++passed;
    else if ([line hasPrefix:@"FAIL "]) ++failed;
    last = line.length > 110 ? [line substringToIndex:110] : line;
    [self show];
}

- (void)next {
    if (step >= steps.count) {
        say([NSString stringWithFormat:@"== end: %lu passed, %lu failed, %lu lines", (unsigned long)passed, (unsigned long)failed, (unsigned long)lines]);
        [self show];
        if (!window) [NSApp terminate:nil];
        return;
    }
    NSString *name = steps[step][0];
    NSTask *task = [NSTask new];
    task.executableURL = [NSBundle.mainBundle.resourceURL URLByAppendingPathComponent:name];
    task.arguments = steps[step][1];
    NSPipe *pipe = [NSPipe pipe];
    task.standardOutput = task.standardError = pipe;
    pending = [NSMutableData data];
    say([NSString stringWithFormat:@"== %@ %@", name, [task.arguments componentsJoinedByString:@" "]]);
    __weak Tool *me = self;
    pipe.fileHandleForReading.readabilityHandler = ^(NSFileHandle *handle) {
        NSData *chunk = handle.availableData;
        dispatch_async(dispatch_get_main_queue(), ^{ [me read:chunk]; });
    };
    task.terminationHandler = ^(NSTask *ended) {
        dispatch_async(dispatch_get_main_queue(), ^{
            pipe.fileHandleForReading.readabilityHandler = nil;
            [me read:[pipe.fileHandleForReading readDataToEndOfFile]];
            [me ended:ended];
        });
    };
    NSError *error;
    if (![task launchAndReturnError:&error]) {
        pipe.fileHandleForReading.readabilityHandler = nil;
        [self took:[NSString stringWithFormat:@"FAIL %@ did not start: %@", name, error.localizedDescription]];
        ++step;
        [self next];
        return;
    }
    [self show];
}

- (void)read:(NSData *)chunk {
    if (!chunk.length) return;
    [pending appendData:chunk];
    const char *bytes = pending.bytes;
    NSUInteger from = 0;
    for (NSUInteger i = 0; i < pending.length; i++) {
        if (bytes[i] != '\n') continue;
        NSString *line = [[NSString alloc] initWithBytes:bytes + from length:i - from encoding:NSUTF8StringEncoding];
        [self took:line ?: @"(a line that is no text)"];
        from = i + 1;
    }
    [pending replaceBytesInRange:NSMakeRange(0, from) withBytes:NULL length:0];
}

- (void)ended:(NSTask *)task {
    if (pending.length) {
        NSString *rest = [[NSString alloc] initWithData:pending encoding:NSUTF8StringEncoding];
        [self took:rest ?: @"(a line that is no text)"];
        pending.length = 0;
    }
    say([NSString stringWithFormat:@"== %@ ended: %@ %d", steps[step][0],
         task.terminationReason == NSTaskTerminationReasonExit ? @"exit" : @"signal", task.terminationStatus]);
    ++step;
    [self next];
}

// "submits" alone of the benchmark: upstream's own figure for a job that is submitted and waited for.
- (void)stepsWith:(NSString *)driver cases:(NSArray<NSString *> *)cases {
    NSArray *with = driver ? @[@"--driver", driver] : @[];
    steps = @[@[@"metal-conformance", [with arrayByAddingObjectsFromArray:cases]], @[@"metal-bench", [with arrayByAddingObject:@"submits"]]];
}

- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    (void)notification;
    NSArray<NSString *> *arguments = NSProcessInfo.processInfo.arguments;
    if (arguments.count >= 4 && [arguments[1] isEqualToString:@"--run"]) {
        logFile = open(arguments[2].fileSystemRepresentation, O_WRONLY | O_APPEND | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0644);
        [self stepsWith:[arguments[3] isEqualToString:@"-"] ? nil : arguments[3] cases:[arguments subarrayWithRange:NSMakeRange(4, arguments.count - 4)]];
        [self next];
        return;
    }
    logFile = open(LogPath.fileSystemRepresentation, O_WRONLY | O_APPEND | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0644);
    [NSApp activateIgnoringOtherApps:YES];
    const io_service_t accelerator = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("IOAccelerator"));
    const kern_return_t answer = accelerator ? routeAnswer(accelerator) : kIOReturnNoDevice;
    say([NSString stringWithFormat:@"== SurfaceTurnip %s at %@: accelerator %s, the route answers %#x, driver bundle %s, its compiler %s", SURFACE_VERSION,
         [NSDate date], accelerator ? "found" : "missing", answer, [NSFileManager.defaultManager fileExistsAtPath:Places[0]] ? "present" : "missing",
         [NSFileManager.defaultManager fileExistsAtPath:Places[1]] ? "present" : "missing"]);
    if (accelerator) IOObjectRelease(accelerator);
    if (answer) {
        NSAlert *none = [NSAlert new];
        none.messageText = accelerator ? @"GPU 没有在新路线上运行" : @"没有找到图形加速器服务";
        none.informativeText = [NSString stringWithFormat:@"内核回答 %#x。刚进桌面时可以过一会儿再打开一次；如果还是这样，说明新路线没有启动成功或者已经停止，"
            @"原因在内核的日志里，请关机把 T5 接回 Mac。", answer];
        [none runModal];
        [NSApp terminate:nil];
        return;
    }
    [self stepsWith:nil cases:@[]];
    window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 760, 300) styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
                                           backing:NSBackingStoreBuffered defer:NO];
    window.title = @"SurfaceTurnip";
    window.releasedWhenClosed = NO;
    text = [NSTextField wrappingLabelWithString:@""];
    text.frame = NSMakeRect(20, 20, 720, 260);
    text.selectable = YES;
    [window.contentView addSubview:text];
    [window center];
    [window makeKeyAndOrderFront:nil];
    [self next];
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)sender {
    (void)sender;
    return YES;
}

@end

int main(void) {
    @autoreleasepool {
        NSApplication *app = NSApplication.sharedApplication;
        static Tool *tool;
        tool = [Tool new];
        app.delegate = tool;
        const BOOL check = NSProcessInfo.processInfo.arguments.count >= 4 && [NSProcessInfo.processInfo.arguments[1] isEqualToString:@"--run"];
        [app setActivationPolicy:check ? NSApplicationActivationPolicyProhibited : NSApplicationActivationPolicyRegular];
        [app run];
    }
    return 0;
}
