// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026, Leo Zhang (the way to WindowServer's rotation). All rights reserved.
// Turns the picture when the Surface is held another way. A launch agent, in the login window and in each user's session; it sleeps until the
// kernel's driver (drivers/sensors/MotionDevice.h) says that another edge of the panel is up.
//
//   surface-rotation                 the agent
//   surface-rotation status          what it sees; changes nothing
//   surface-rotation turn DEGREES    turns the picture once: 0, 90, 180 or 270, clockwise
//   surface-rotation lock | unlock   keeps the picture as it is, or lets it turn again
//   surface-rotation rate [HZ]       the modes of this size that differ only in the rate; with HZ: takes that one for 20 seconds
//   surface-rotation color           the colour profile that the built-in panel has
//   surface-rotation color ours      takes the one that comes with us; color before: goes back to the one from before, or to Display P3
//   surface-rotation ending [ask]    whether it may shut the system down when the battery is empty; with ASK: the system asks the user for that
//
// WindowServer draws the turned picture itself and converts the touches, as for any display; the driver of the screen notices nothing. No public
// function sets the angle, CoreGraphics only reads it. As in yzddmr6/onepluspad-2pro-macos (7e6ee045, Sm8750Rotate/daemon/sm8750-rotated.m,
// BSD-2-Clause-Patent) it is set by MonitorPanel, a private framework, the way System Settings does; its methods are looked up by name and
// compared with the types they have there before any is called. If something differs, nothing is turned and the log says so.
//
// 27.3-1.1.8: it also takes the refresh rate down when the display's driver names a limit, in the saver mode, and back again (Capper.h). That needs nothing
// private: CoreGraphics changes the mode, for as long as this program runs.
//
// 27.3-1.1.21: it gives the built-in panel its measured colour profile, once for each user (PanelColor.h), by ColorSync's public interface. An external display is never touched.
//
// 27.3-1.1.21: when the battery is nearly empty it has the system shut down, as if the user had chosen it, so that every program can save first. The driver of the battery says when (SurfaceEnding,
// platform/sam/SurfaceSAM.cpp); nobody else can. That is the event of Apple's QA1134 to the login window, and the system lets a program send it only if the user has agreed once. The question is never put by
// itself, only by "ending ask" with somebody in front of the machine; without the user's yes nothing is sent, the driver hears why, and the kernel ends the programs in order itself.
//
// The log: log show --last 10m --predicate 'subsystem == "org.surfacedarwin.rotation"'
#import <Foundation/Foundation.h>
#include <ColorSync/ColorSync.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreServices/CoreServices.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/IOMessage.h>
#include <dlfcn.h>
#include <notify.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <os/log.h>
#include <time.h>
#include "Capper.h"
#include "PanelColor.h"
#include "Turner.h"

#define NAME "org.surfacedarwin.rotation"
static NSString *const kDriver = @"SurfaceMotionDevice", *const kScreen = @"AppleParavirtDisplay";
static os_log_t gLog;
static bool gLoud;      // also to the terminal
#define say(...) do { NSString *line_ = [NSString stringWithFormat:__VA_ARGS__]; os_log(gLog, "%{public}@", line_); if (gLoud) puts(line_.UTF8String); } while (0)

static uint64_t nowMs(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000000; }

// ---- the display
// The built-in one. A panel that the display's driver does not know it calls external (SurfaceDisplay.cpp): then the only display there is.
static CGDirectDisplayID panel(void)
{
    CGDirectDisplayID ids[8];
    uint32_t n = 0;
    if (CGGetOnlineDisplayList(8, ids, &n) != kCGErrorSuccess) return kCGNullDirectDisplay;
    for (uint32_t i = 0; i < n; ++i) if (CGDisplayIsBuiltin(ids[i])) return ids[i];
    return n == 1 ? ids[0] : kCGNullDirectDisplay;
}

static int degreesShown(CGDirectDisplayID d) { return d ? ((int)(CGDisplayRotation(d) + 0.5) % 360 + 360) % 360 : -1; }

// Another user may be in front of this session. The login window has no such entry, and is in front.
static bool inFront(void)
{
    NSDictionary *s = CFBridgingRelease(CGSessionCopyCurrentDictionary());
    NSNumber *on = s[(__bridge NSString *)kCGSessionOnConsoleKey];
    return !on || on.boolValue;
}

static bool typed(Method m, const char *want)
{
    char s[32];
    size_t n = 0;
    for (const char *t = m ? method_getTypeEncoding(m) : ""; *t && n + 1 < sizeof(s); ++t) if (*t < '0' || *t > '9') s[n++] = *t;
    s[n] = 0;
    return !strcmp(s, want);
}

// The panel as MonitorPanel knows it, or nil and WHY.
static id monitor(CGDirectDisplayID d, NSString **why)
{
    static Class manager, display;
    static bool looked, good;
    if (!looked) {
        looked = true;
        if (dlopen("/System/Library/PrivateFrameworks/MonitorPanel.framework/MonitorPanel", RTLD_LAZY)) {
            manager = objc_getClass("MPDisplayMgr");
            display = objc_getClass("MPDisplay");
            good = manager && display && typed(class_getClassMethod(manager, sel_registerName("sharedMgr")), "@@:") &&
                   typed(class_getInstanceMethod(manager, sel_registerName("displayWithID:")), "@@:i") &&
                   typed(class_getInstanceMethod(display, sel_registerName("canChangeOrientation")), "B@:") &&
                   typed(class_getInstanceMethod(display, sel_registerName("setOrientation:")), "v@:i");
        }
    }
    if (!good) { *why = @"this system's MonitorPanel is another one"; return nil; }
    id all = ((id (*)(Class, SEL))objc_msgSend)(manager, sel_registerName("sharedMgr"));
    id one = ((id (*)(id, SEL, int))objc_msgSend)(all, sel_registerName("displayWithID:"), (int)d);
    if (!one || ![one isKindOfClass:display]) { *why = @"MonitorPanel does not know the panel"; return nil; }
    if (!((BOOL (*)(id, SEL))objc_msgSend)(one, sel_registerName("canChangeOrientation"))) { *why = @"WindowServer does not turn this display"; return nil; }
    return one;
}

static bool turn(CGDirectDisplayID d, int degrees)
{
    NSString *why = nil;
    const int before = degreesShown(d);
    id one = d ? monitor(d, &why) : nil;
    if (!one) { say(@"not turned to %d degrees: %@", degrees, why ?: @"no display of ours"); return false; }
    ((void (*)(id, SEL, int))objc_msgSend)(one, sel_registerName("setOrientation:"), degrees);
    say(@"asked for %d degrees, %d are shown", degrees, before);
    return true;
}

// ---- the rate
static int rateShown(CGDirectDisplayID d)
{
    CGDisplayModeRef now = d ? CGDisplayCopyDisplayMode(d) : NULL;
    const int hz = now ? (int)(CGDisplayModeGetRefreshRate(now) + 0.5) : 0;
    if (now) CGDisplayModeRelease(now);
    return hz;
}

// The modes that differ from the one now only in the rate.
static NSArray *sameSize(CGDirectDisplayID d)
{
    CGDisplayModeRef now = d ? CGDisplayCopyDisplayMode(d) : NULL;
    if (!now) return @[];
    NSArray *all = CFBridgingRelease(CGDisplayCopyAllDisplayModes(d, (__bridge CFDictionaryRef)@{(__bridge NSString *)kCGDisplayShowDuplicateLowResolutionModes: @YES}));
    NSMutableArray *same = [NSMutableArray new];
    for (id one in all) {
        CGDisplayModeRef m = (__bridge CGDisplayModeRef)one;
        if (CGDisplayModeGetWidth(m) == CGDisplayModeGetWidth(now) && CGDisplayModeGetHeight(m) == CGDisplayModeGetHeight(now) &&
            CGDisplayModeGetPixelWidth(m) == CGDisplayModeGetPixelWidth(now) && CGDisplayModeGetPixelHeight(m) == CGDisplayModeGetPixelHeight(now) &&
            CGDisplayModeIsUsableForDesktopGUI(m)) [same addObject:one];
    }
    CGDisplayModeRelease(now);
    return same;
}

static bool takeRate(CGDirectDisplayID d, int hz)
{
    CGDisplayModeRef best = NULL;
    for (id one in sameSize(d)) {
        CGDisplayModeRef m = (__bridge CGDisplayModeRef)one;
        if (cap_is((int)(CGDisplayModeGetRefreshRate(m) + 0.5), hz)) { best = m; break; }
    }
    if (!best) { say(@"there is no mode with %d Hz", hz); return false; }
    CGDisplayConfigRef change;
    CGError rc = CGBeginDisplayConfiguration(&change);
    if (!rc && (rc = CGConfigureDisplayWithDisplayMode(change, d, best, NULL))) CGCancelDisplayConfiguration(change);
    else if (!rc) rc = CGCompleteDisplayConfiguration(change, kCGConfigureForAppOnly);      // not the user's choice, and over when this program ends
    say(@"asked for %d Hz: %d", hz, rc);
    return !rc;
}

// ---- the driver
static io_service_t gScreen;            // the display's, which names the limit
static io_object_t gScreenInterest;
static Capper gCapper;
static io_service_t gDriver;
static io_object_t gInterest;
static IONotificationPortRef gPort;

static long number(NSString *key, long none)
{
    NSNumber *n = gDriver ? CFBridgingRelease(IORegistryEntryCreateCFProperty(gDriver, (__bridge CFStringRef)key, NULL, 0)) : nil;
    return [n isKindOfClass:NSNumber.class] ? n.longValue : none;
}

// The other drivers go by it: which speaker is left, which volume button is up.
static void tell(int degrees)
{
    if (!gDriver || number(@"SurfaceRotation", -1) == degrees) return;
    const kern_return_t rc = IORegistryEntrySetCFProperty(gDriver, CFSTR("SurfaceRotation"), (__bridge CFNumberRef)@(degrees));
    if (rc) say(@"the driver did not take %d degrees: %#x", degrees, rc);
}

// ---- an empty battery
static io_service_t gBattery;
static io_object_t gBatteryInterest;
static int gEndToken;
enum { kEndAllowed = 1, kEndUnasked, kEndRefused, kEndUnknown };     // what the agent leaves for "ending"; 0: there is no agent

// To whom, or whether it may. The system's answer comes at once, but for ASK, which waits for the user.
static OSStatus shutDown(bool send, bool ask)
{
    const ProcessSerialNumber window = {0, 1};      // kSystemProcess: the login window of this session (QA1134)
    AEAddressDesc to = {typeNull, NULL};
    OSStatus err = AECreateDesc(typeProcessSerialNumber, &window, sizeof(window), &to);
    if (!err) err = AEDeterminePermissionToAutomateTarget(&to, kCoreEventClass, kAEShutDown, ask);
    if (!err && send) {
        AppleEvent event = {typeNull, NULL}, reply = {typeNull, NULL};
        err = AECreateAppleEvent(kCoreEventClass, kAEShutDown, &to, kAutoGenerateReturnID, kAnyTransactionID, &event);
        if (!err) err = AESendMessage(&event, &reply, kAENoReply | kAEDoNotPromptForUserConsent, kAEDefaultTimeout);
        AEDisposeDesc(&event);
        AEDisposeDesc(&reply);
    }
    AEDisposeDesc(&to);
    return err;
}

static void mayEnd(bool ask)
{
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        const OSStatus err = shutDown(false, ask);
        notify_set_state(gEndToken, !err ? kEndAllowed : err == errAEEventWouldRequireUserConsent ? kEndUnasked : err == errAEEventNotPermitted ? kEndRefused : kEndUnknown);
        say(@"shutting down for an empty battery: %d", (int)err);
    });
}

// Of the session in front, and not in the login window, where nobody has anything to save.
static void lookEnding(void)
{
    static bool done;
    NSNumber *left = gBattery && !done ? CFBridgingRelease(IORegistryEntryCreateCFProperty(gBattery, CFSTR("SurfaceEnding"), NULL, 0)) : nil;
    NSDictionary *s = CFBridgingRelease(CGSessionCopyCurrentDictionary());
    if (![left isKindOfClass:NSNumber.class] || left.intValue <= 0 || ![s[(__bridge NSString *)kCGSessionLoginDoneKey] boolValue] || !inFront()) return;
    done = true;
    const OSStatus err = shutDown(true, false);
    say(@"the battery is nearly empty, %d seconds are left; asked the system to shut down: %d", left.intValue, (int)err);
    const kern_return_t rc = IORegistryEntrySetCFProperty(gBattery, CFSTR("SurfaceEndAnswer"), (__bridge CFNumberRef)@((int)err));
    if (rc) say(@"the driver did not take the answer: %#x", rc);
}

// ---- the agent
static Turner gTurner;
static CFRunLoopTimerRef gTimer;

static bool locked(void)
{
    CFPreferencesAppSynchronize(CFSTR(NAME));
    return CFPreferencesGetAppBooleanValue(CFSTR("Locked"), CFSTR(NAME), NULL);
}

// Another order of the four angles, for the edges top, left, bottom and right: defaults write org.surfacedarwin.rotation Map -array 0 90 180 270
static void readMap(void)
{
    NSArray *map = CFBridgingRelease(CFPreferencesCopyAppValue(CFSTR("Map"), CFSTR(NAME)));
    if (![map isKindOfClass:NSArray.class] || map.count != 4) return;
    int to[4];
    for (unsigned i = 0; i < 4; ++i) {
        to[i] = [map[i] respondsToSelector:@selector(intValue)] ? [map[i] intValue] : -1;
        if (!turner_angle(to[i])) return;
    }
    memcpy(gTurner.map, to, sizeof(to));
    say(@"the angles are %d, %d, %d, %d", to[0], to[1], to[2], to[3]);
}

static int limit(void)
{
    NSNumber *n = gScreen ? CFBridgingRelease(IORegistryEntryCreateCFProperty(gScreen, CFSTR("SurfaceRateCap"), NULL, 0)) : nil;
    return [n isKindOfClass:NSNumber.class] && (n.intValue == 90 || !n.intValue) ? n.intValue : -1;
}

// Returns in how many seconds to look again.
static double lookRate(void)
{
    static bool inside, again;
    if (inside) { again = true; return 1e9; }
    if (!gScreen) return 1e9;
    inside = true;          // a change calls back while it is being made
    again = false;
    const CGDirectDisplayID d = panel();
    const int shown = d && CGDisplayIsBuiltin(d) && !CGDisplayIsAsleep(d) && inFront() ? rateShown(d) : 0;
    const int before = gCapper.before, what = capper_step(&gCapper, limit(), shown, nowMs());
    if (what != kCapNothing) {
        const bool taken = takeRate(d, what == kCapLower ? 90 : before);
        capper_seen(&gCapper, rateShown(d), !taken);
    }
    inside = false;
    if (again) return 0.05;
    const uint64_t due = capper_due(&gCapper), now = nowMs();
    return !due ? 1e9 : due <= now ? 0.05 : (double)(due - now) / 1000;
}

static void look(void)
{
    static bool inside, again;
    if (inside) { again = true; return; }       // a turn calls back while it is being made
    inside = true;
    double rest = 1e9;
    for (unsigned i = 0; i < 4; ++i) {
        again = false;
        const CGDirectDisplayID d = panel();
        const int edge = (int)number(@"SurfaceEdge", kEdgeNone), shown = degreesShown(d);
        const bool keep = locked();
        if (!d || CGDisplayIsAsleep(d) || !inFront()) { rest = edge == gTurner.followed ? 1e9 : 5; break; }
        tell(shown);
        const int to = turner_step(&gTurner, edge, shown, keep, nowMs());
        if (to >= 0) {
            say(@"edge %d is up%@", edge, keep ? @" (locked)" : @"");
            (void)turn(d, to);
            again = again || degreesShown(d) != shown;
        }
        const uint64_t due = turner_due(&gTurner, edge, keep), now = nowMs();
        rest = !due ? 1e9 : due <= now ? 0.05 : (double)(due - now) / 1000;
        if (!again) break;
    }
    inside = false;
    const double rate = lookRate();
    if (rate < rest) rest = rate;
    if (gTimer) CFRunLoopTimerSetNextFireDate(gTimer, CFAbsoluteTimeGetCurrent() + rest);
}

static void heard(void *ctx, io_service_t service, natural_t type, void *argument)
{
    (void)ctx; (void)service; (void)argument;
    if (type == kIOMessageServiceIsTerminated) {
        IOObjectRelease(gInterest);
        IOObjectRelease(gDriver);
        gInterest = gDriver = 0;
    } else if (type == kIOMessageServicePropertyChange) look();
}

static void heardScreen(void *ctx, io_service_t service, natural_t type, void *argument)
{
    (void)ctx; (void)service; (void)argument;
    if (type == kIOMessageServicePropertyChange) look();
}

static void found(void *ctx, io_iterator_t all)
{
    (void)ctx;
    for (io_service_t s; (s = IOIteratorNext(all));) {
        if (gDriver) { IOObjectRelease(s); continue; }
        gDriver = s;
        if (gPort) IOServiceAddInterestNotification(gPort, s, kIOGeneralInterest, heard, NULL, &gInterest);
    }
    if (gPort) look();
}

// The display's driver: the one that names a limit, for an external display has one of its own. It does so before the first picture, if it does at all.
static void foundScreen(void *ctx, io_iterator_t all)
{
    (void)ctx;
    for (io_service_t s; (s = IOIteratorNext(all));) {
        CFTypeRef has = gScreen ? NULL : IORegistryEntryCreateCFProperty(s, CFSTR("SurfaceRateCap"), NULL, 0);
        if (!has) { IOObjectRelease(s); continue; }
        CFRelease(has);
        gScreen = s;
        if (gPort) IOServiceAddInterestNotification(gPort, s, kIOGeneralInterest, heardScreen, NULL, &gScreenInterest);
    }
    if (gPort) look();
}

static void heardBattery(void *ctx, io_service_t service, natural_t type, void *argument)
{
    (void)ctx; (void)service; (void)argument;
    if (type == kIOMessageServicePropertyChange) lookEnding();
}

static void foundBattery(void *ctx, io_iterator_t all)
{
    (void)ctx;
    for (io_service_t s; (s = IOIteratorNext(all));) {
        if (gBattery) { IOObjectRelease(s); continue; }
        gBattery = s;
        IOServiceAddInterestNotification(gPort, s, kIOGeneralInterest, heardBattery, NULL, &gBatteryInterest);
    }
    lookEnding();
}

static void changed(CGDirectDisplayID d, CGDisplayChangeSummaryFlags flags, void *ctx)
{
    (void)d; (void)ctx;
    if (!(flags & kCGDisplayBeginConfigurationFlag)) look();
}

// ---- the colours
// The panel whose numbers these are: built in, and the display's driver has known it by its name.
static bool measured(CGDirectDisplayID d)
{
    if (!d || !CGDisplayIsBuiltin(d)) return false;
    bool found = false;
    io_iterator_t all;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching(kScreen.UTF8String), &all)) return false;
    for (io_service_t s; (s = IOIteratorNext(all)); IOObjectRelease(s)) {
        CFTypeRef has = IORegistryEntryCreateCFProperty(s, CFSTR("SurfaceRateCap"), NULL, 0);
        if (has) { found = true; CFRelease(has); }
    }
    IOObjectRelease(all);
    return found;
}

// The file that somebody has chosen for D, or nil for none. KNOWN: ColorSync has this display at all.
static NSString *colorNow(CGDirectDisplayID d, bool *known)
{
    *known = false;
    CFUUIDRef who = d ? CGDisplayCreateUUIDFromDisplayID(d) : NULL;
    if (!who) return nil;
    NSDictionary *all = CFBridgingRelease(ColorSyncDeviceCopyDeviceInfo(kColorSyncDisplayDeviceClass, who));
    CFRelease(who);
    *known = all != nil;
    NSDictionary *factory = all[(__bridge NSString *)kColorSyncFactoryProfiles], *custom = all[(__bridge NSString *)kColorSyncCustomProfiles];
    NSString *byDefault = (__bridge NSString *)kColorSyncDeviceDefaultProfileID;
    id url = custom[factory[byDefault] ?: @"1"] ?: custom[byDefault];
    return [url isKindOfClass:NSURL.class] ? [url path] : [url isKindOfClass:NSString.class] ? ([NSURL URLWithString:url].path ?: url) : nil;
}

// PATH nil: none, and then the system's own description of the display counts again. For this user alone.
static bool colorTake(CGDirectDisplayID d, NSString *path)
{
    CFUUIDRef who = d ? CGDisplayCreateUUIDFromDisplayID(d) : NULL;
    if (!who) return false;
    NSDictionary *what = @{(__bridge NSString *)kColorSyncDeviceDefaultProfileID: path ? [NSURL fileURLWithPath:path] : (id)NSNull.null};
    const bool good = ColorSyncDeviceSetCustomProfiles(kColorSyncDisplayDeviceClass, who, (__bridge CFDictionaryRef)what);
    CFRelease(who);
    bool known;
    NSString *now = colorNow(d, &known);
    return good && known && (now == path || [now isEqual:path]);
}

// BEFORE: what there was, for the way back; nil: it stays as it was noted.
static bool colorNote(NSString *before)
{
    if (before) CFPreferencesSetAppValue(CFSTR("ColorBefore"), (__bridge CFStringRef)before, CFSTR(NAME));
    CFPreferencesSetAppValue(CFSTR("ColorDone"), kCFBooleanTrue, CFSTR(NAME));
    return CFPreferencesAppSynchronize(CFSTR(NAME));
}

static bool colorFile(void)
{
    ColorSyncProfileRef p = ColorSyncProfileCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:@COLOR_OURS], NULL);
    const bool good = p && ColorSyncProfileVerify(p, NULL, NULL);
    if (p) CFRelease(p);
    return good;
}

// At the beginning of a user's session; the system needs a moment to know its displays. TRIES more, ten seconds apart.
static void colorOnce(unsigned tries)
{
    if (getuid() < 500 || CFPreferencesGetAppBooleanValue(CFSTR("ColorDone"), CFSTR(NAME), NULL)) return;       // the login window's
    const CGDirectDisplayID d = panel();
    bool known;
    NSString *now = colorNow(d, &known);
    const int step = color_step(known && measured(d), colorFile(), false, now.fileSystemRepresentation);
    // The note first: what cannot be noted would be done again each time.
    if (step == kColorKeep) { if (colorNote(nil)) say(@"the panel keeps the colour profile that somebody has chosen"); return; }
    if (step == kColorTake && colorNote(now ?: @"")) {
        const bool good = colorTake(d, @COLOR_OURS);
        say(@"the panel's measured colour profile: %@", good ? @"taken" : @"not taken by the system");
        if (good) return;
        CFPreferencesSetAppValue(CFSTR("ColorDone"), NULL, CFSTR(NAME));
        CFPreferencesAppSynchronize(CFSTR(NAME));
    }
    if (tries) dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 10 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{ colorOnce(tries - 1); });
}

static int agent(void)
{
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{ colorOnce(6); });
    turner_begin(&gTurner);
    readMap();
    gTimer = CFRunLoopTimerCreateWithHandler(NULL, CFAbsoluteTimeGetCurrent() + 1e9, 1e9, 0, 0, ^(CFRunLoopTimerRef t) { (void)t; look(); });
    CFRunLoopAddTimer(CFRunLoopGetMain(), gTimer, kCFRunLoopDefaultMode);
    CGDisplayRegisterReconfigurationCallback(changed, NULL);
    int token;
    notify_register_dispatch(NAME ".look", &token, dispatch_get_main_queue(), ^(int t) { (void)t; look(); });
    IONotificationPortRef port = IONotificationPortCreate(kIOMainPortDefault);
    CFRunLoopAddSource(CFRunLoopGetMain(), IONotificationPortGetRunLoopSource(port), kCFRunLoopDefaultMode);
    gPort = port;
    io_iterator_t all;
    if (IOServiceAddMatchingNotification(port, kIOFirstMatchNotification, IOServiceMatching(kDriver.UTF8String), found, NULL, &all)) return 1;
    io_iterator_t screens;
    const bool has = !IOServiceAddMatchingNotification(port, kIOFirstMatchNotification, IOServiceMatching(kScreen.UTF8String), foundScreen, NULL, &screens);
    int ask;
    notify_register_check(NAME ".ending", &gEndToken);
    notify_register_dispatch(NAME ".ending.ask", &ask, dispatch_get_main_queue(), ^(int t) { (void)t; if (inFront()) mayEnd(true); });
    mayEnd(false);
    io_iterator_t batteries;
    if (!IOServiceAddMatchingNotification(port, kIOFirstMatchNotification, IOServiceMatching("SurfaceSAM"), foundBattery, NULL, &batteries)) foundBattery(NULL, batteries);
    say(@"begun, %d degrees and %d Hz are shown", degreesShown(panel()), rateShown(panel()));
    found(NULL, all);
    if (has) foundScreen(NULL, screens);
    CFRunLoopRun();
    return 0;
}

// ---- the commands
static int status(void)
{
    NSString *why = nil;
    const CGDirectDisplayID d = panel();
    const bool can = d && monitor(d, &why);
    static const char *const edges[] = {"none, or the machine lies flat", "top", "left", "bottom", "right"};
    const long edge = number(@"SurfaceEdge", kEdgeNone);
    printf("screen    %d degrees, %.0f x %.0f, %s\n", degreesShown(d), d ? CGDisplayBounds(d).size.width : 0, d ? CGDisplayBounds(d).size.height : 0,
           can ? "can be turned" : (why ?: @"no display of ours").UTF8String);
    printf("sensor    %s\n", gDriver ? "there" : "not there");
    printf("edge up   %s\n", edges[edge >= kEdgeTop && edge <= kEdgeRight ? edge + 1 : 0]);
    printf("drivers   %ld degrees\n", number(@"SurfaceRotation", 0));
    printf("locked    %s\n", locked() ? "yes" : "no");
    printf("rate      %d Hz\n", rateShown(d));
    return can ? 0 : 1;
}

static int turnOnce(int degrees)
{
    const CGDirectDisplayID d = panel();
    if (!turner_angle(degrees)) { fprintf(stderr, "0, 90, 180 or 270\n"); return 2; }
    if (!turn(d, degrees)) return 1;
    for (unsigned i = 0; i < 50 && degreesShown(d) != degrees; ++i) CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.1, false);
    const int shown = degreesShown(d);
    say(@"%d degrees are shown, %.0f x %.0f", shown, CGDisplayBounds(d).size.width, CGDisplayBounds(d).size.height);
    if (shown == degrees) tell(shown);
    return shown == degrees ? 0 : 1;
}

// For a look at how the system changes: how long it takes, and what is seen of it.
static int rate(int hz)
{
    const CGDirectDisplayID d = panel();
    for (id one in sameSize(d)) printf("%.2f Hz%s\n", CGDisplayModeGetRefreshRate((__bridge CGDisplayModeRef)one), cap_is(rateShown(d), (int)(CGDisplayModeGetRefreshRate((__bridge CGDisplayModeRef)one) + 0.5)) ? "  now" : "");
    if (!hz) return d ? 0 : 1;
    const uint64_t from = nowMs();
    if (!takeRate(d, hz)) return 1;
    const uint64_t asked = nowMs();
    for (unsigned i = 0; i < 100 && !cap_is(rateShown(d), hz); ++i) CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, false);
    printf("asked in %llu ms, seen after %llu ms; %d Hz now, for 20 seconds\n", asked - from, nowMs() - from, rateShown(d));
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 20, false);
    return 0;           // and the system goes back by itself
}

// WHAT: nil to look, or "ours" or "before".
static int color(const char *what)
{
    const CGDirectDisplayID d = panel();
    bool known;
    NSString *now = colorNow(d, &known);
    if (!known || !measured(d)) { fprintf(stderr, "the built-in panel is not one that was measured\n"); return 1; }
    if (what) {
        const bool ours = !strcmp(what, "ours");
        if (!ours && strcmp(what, "before")) return 2;
        if (ours && !colorFile()) { fprintf(stderr, "%s is not there\n", COLOR_OURS); return 1; }
        NSString *was = CFBridgingRelease(CFPreferencesCopyAppValue(CFSTR("ColorBefore"), CFSTR(NAME)));
        NSString *to = ours ? @COLOR_OURS : ![was isKindOfClass:NSString.class] ? @COLOR_P3 : was.length ? was : nil;
        // The agent does not come back to it, whichever it is.
        if (!colorNote(ours && ![now isEqual:@COLOR_OURS] ? now ?: @"" : nil) || !colorTake(d, to)) { fprintf(stderr, "not taken\n"); return 1; }
        now = to;
    }
    printf("%s\n", now ? now.fileSystemRepresentation : "none chosen: as the system describes the display itself");
    return 0;
}

// The permission belongs to the agent, so the agent asks for it, and this only tells what it has found.
static int ending(bool ask)
{
    static const char *const words[] = {"no agent", "allowed", "not asked yet", "refused (System Settings, Privacy & Security, Automation)", "not known"};
    int token;
    uint64_t now = 0;
    if (notify_register_check(NAME ".ending", &token) || notify_get_state(token, &now)) return 1;
    if (ask && now != kEndAllowed && now) {
        notify_post(NAME ".ending.ask");
        for (unsigned i = 0; i < 120 && now != kEndAllowed && !(now == kEndRefused && i); ++i) { sleep(1); notify_get_state(token, &now); }
    }
    puts(words[now <= kEndUnknown ? now : kEndUnknown]);
    return now == kEndAllowed ? 0 : 1;
}

static int lock(bool on)
{
    CFPreferencesSetAppValue(CFSTR("Locked"), on ? kCFBooleanTrue : kCFBooleanFalse, CFSTR(NAME));
    if (!CFPreferencesAppSynchronize(CFSTR(NAME))) return 1;
    notify_post(NAME ".look");
    puts(on ? "locked" : "unlocked");
    return 0;
}

int main(int argc, char **argv)
{
    @autoreleasepool {
        gLog = os_log_create(NAME, "agent");
        if (argc == 1) return agent();
        gLoud = true;
        gDriver = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching(kDriver.UTF8String));
        const char *what = argv[1];
        if (argc == 2 && !strcmp(what, "status")) return status();
        if (!strcmp(what, "rate") && argc <= 3) return rate(argc == 3 ? atoi(argv[2]) : 0);
        if (!strcmp(what, "ending") && (argc == 2 || (argc == 3 && !strcmp(argv[2], "ask")))) return ending(argc == 3);
        if (argc == 3 && !strcmp(what, "turn")) return turnOnce(atoi(argv[2]));
        if (!strcmp(what, "color") && argc <= 3 && (argc == 2 || !strcmp(argv[2], "ours") || !strcmp(argv[2], "before"))) return color(argc == 3 ? argv[2] : NULL);
        if (argc == 2 && (!strcmp(what, "lock") || !strcmp(what, "unlock"))) return lock(what[0] == 'l');
        fprintf(stderr, "surface-rotation [status | turn DEGREES | lock | unlock | rate [HZ] | color [ours | before] | ending [ask]]\n");
        return 2;
    }
}
