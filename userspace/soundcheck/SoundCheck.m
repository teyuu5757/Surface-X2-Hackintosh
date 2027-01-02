/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
 * 27.3-1.2.0. SoundCheck [short | listen]. Plays the quiet tones of check.h on the Surface's speakers, listens with its microphones at the same time, and prints figures. Nothing that was recorded is ever written anywhere: it is in this
 * program's memory until it ends. No setting is changed. It stops playing at once if somebody moves the volume.
 * LISTEN is something else: a small window with two sounds to choose from, A and B, while music of the user's own plays. It says on its output what was clicked; listen.sh does it. */
#import <AVFoundation/AVFoundation.h>
#import <AppKit/AppKit.h>
#import <CoreAudio/CoreAudio.h>
#include <mach/mach_time.h>
#include <stdatomic.h>
#include "check.h"

static Plan gPlan;
static float *gTake;
static uint32_t gRoom;
static _Atomic uint32_t gPlayed, gTaken;
static _Atomic bool gPlaying, gGone;

static OSStatus plays(AudioObjectID d, const AudioTimeStamp *n, const AudioBufferList *in, const AudioTimeStamp *it, AudioBufferList *to, const AudioTimeStamp *ot, void *c)
{
    (void)d; (void)n; (void)in; (void)it; (void)ot; (void)c;
    for (UInt32 b = 0; b < to->mNumberBuffers; ++b) memset(to->mBuffers[b].mData, 0, to->mBuffers[b].mDataByteSize);
    if (to->mNumberBuffers != 1 || to->mBuffers[0].mNumberChannels != 2) { atomic_store(&gGone, true); return 0; }
    if (!atomic_load(&gPlaying)) return 0;
    const uint32_t at = atomic_load(&gPlayed), want = to->mBuffers[0].mDataByteSize / 8, left = gPlan.frames - at, have = want < left ? want : left;
    memcpy(to->mBuffers[0].mData, gPlan.play + 2 * at, have * 8);
    atomic_store(&gPlayed, at + have);
    return 0;
}
static OSStatus takes(AudioObjectID d, const AudioTimeStamp *n, const AudioBufferList *in, const AudioTimeStamp *it, AudioBufferList *to, const AudioTimeStamp *ot, void *c)
{
    (void)d; (void)n; (void)it; (void)to; (void)ot; (void)c;
    if (in->mNumberBuffers != 1 || in->mBuffers[0].mNumberChannels != 2) { atomic_store(&gGone, true); return 0; }
    if (!atomic_load(&gPlaying)) return 0;
    const uint32_t at = atomic_load(&gTaken), want = in->mBuffers[0].mDataByteSize / 8, left = gRoom - at, have = want < left ? want : left;
    memcpy(gTake + 2 * at, in->mBuffers[0].mData, have * 8);
    atomic_store(&gTaken, at + have);
    return 0;
}
static bool get(AudioObjectID o, AudioObjectPropertySelector s, AudioObjectPropertyScope scope, void *to, UInt32 bytes)
{
    const AudioObjectPropertyAddress a = {s, scope, kAudioObjectPropertyElementMain};
    UInt32 n = bytes;
    return AudioObjectGetPropertyData(o, &a, 0, NULL, &n, to) == noErr && n == bytes;
}
static AudioObjectID find(CFStringRef uid)
{
    const AudioObjectPropertyAddress a = {kAudioHardwarePropertyTranslateUIDToDevice, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    AudioObjectID d = kAudioObjectUnknown; UInt32 n = sizeof(d);
    return AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, sizeof(uid), &uid, &n, &d) == noErr ? d : kAudioObjectUnknown;
}
/* The volume in dB, and whether it is muted. */
static bool volume(AudioObjectID device, Float32 *db, UInt32 *muted)
{
    const AudioObjectPropertyAddress a = {kAudioObjectPropertyControlList, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    AudioObjectID list[16]; UInt32 n = sizeof(list); bool found = false;
    *muted = 0;
    if (AudioObjectGetPropertyData(device, &a, 0, NULL, &n, list)) return false;
    for (UInt32 i = 0; i < n / sizeof(list[0]); ++i) {
        AudioClassID kind = 0;
        if (!get(list[i], kAudioObjectPropertyClass, kAudioObjectPropertyScopeGlobal, &kind, sizeof(kind))) continue;
        if (kind == kAudioVolumeControlClassID) found |= get(list[i], kAudioLevelControlPropertyDecibelValue, kAudioObjectPropertyScopeGlobal, db, sizeof(*db));
        if (kind == kAudioMuteControlClassID) (void)get(list[i], kAudioBooleanControlPropertyValue, kAudioObjectPropertyScopeGlobal, muted, sizeof(*muted));
    }
    return found;
}
static double seconds(uint64_t t) { mach_timebase_info_data_t b; mach_timebase_info(&b); return (double)t * b.numer / b.denom / 1e9; }
static void nap(double s) { CFRunLoopRunInMode(kCFRunLoopDefaultMode, s, false); }
static int no(const char *why) { printf("NOT DONE: %s\n", why); fflush(stdout); return 1; }

@interface Chooser : NSObject <NSWindowDelegate>
@property NSButton *a, *b;
@end
@implementation Chooser
- (void)say:(NSButton *)from { printf("%s\n", from == self.a ? "A" : "B"); fflush(stdout); self.a.state = from == self.a; self.b.state = from == self.b; }
- (void)like:(NSButton *)from { printf("like %s\n", (const char *[]){"A", "B", "same"}[from.tag]); fflush(stdout); [NSApp terminate:nil]; }
- (void)windowWillClose:(NSNotification *)n { (void)n; printf("like none\n"); fflush(stdout); [NSApp terminate:nil]; }
@end
static int listens(void)
{
    const bool zh = [NSLocale.preferredLanguages.firstObject hasPrefix:@"zh"];
    Chooser *c = [Chooser new];
    NSWindow *w = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 460, 230) styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable backing:NSBackingStoreBuffered defer:NO];
    w.title = zh ? @"听一听，选一个" : @"Listen and choose"; w.level = NSFloatingWindowLevel; w.releasedWhenClosed = NO; w.delegate = c;
    NSTextField *say = [NSTextField wrappingLabelWithString:zh ? @"放一段你熟悉的音乐，随意来回点 A 和 B，随时可以切换。听够了，在下面选一个。" : @"Play music that you know and switch between A and B as often as you like. Then choose below."];
    say.frame = NSMakeRect(20, 165, 420, 45); [w.contentView addSubview:say];
    for (int i = 0; i < 2; ++i) {
        NSButton *b = [NSButton buttonWithTitle:i ? @"B" : @"A" target:c action:@selector(say:)];
        b.frame = NSMakeRect(20 + 215 * i, 80, 205, 70); b.buttonType = NSButtonTypePushOnPushOff; b.bezelStyle = NSBezelStyleRegularSquare; b.font = [NSFont boldSystemFontOfSize:30];
        [w.contentView addSubview:b]; if (i) c.b = b; else c.a = b;
    }
    NSArray *likes = zh ? @[@"A 更好", @"B 更好", @"差不多"] : @[@"A is better", @"B is better", @"No difference"];
    for (int i = 0; i < 3; ++i) { NSButton *b = [NSButton buttonWithTitle:likes[(NSUInteger)i] target:c action:@selector(like:)]; b.tag = i; b.frame = NSMakeRect(15 + 145 * i, 20, 140, 36); [w.contentView addSubview:b]; }
    c.a.state = NSControlStateValueOn; printf("A\n"); fflush(stdout);
    [w center]; [w makeKeyAndOrderFront:nil]; [NSApp activateIgnoringOtherApps:YES];
    [NSApp run];
    return 0;
}

int main(int argc, char **argv)
{
    const bool brief = argc > 1 && !strcmp(argv[1], "short");
    @autoreleasepool {
        [NSApplication sharedApplication];
        NSApp.activationPolicy = NSApplicationActivationPolicyAccessory;
        if (argc > 1 && !strcmp(argv[1], "listen")) return listens();
        const AudioObjectID out = find(CFSTR("SurfaceAudio-Speakers")), in = find(CFSTR("SurfaceAudio-Microphones"));
        if (!out || !in) return no("the Surface's own speakers or microphones are not there");
        Float64 rate[2] = {0}; UInt32 busy = 0, muted = 0; Float32 was = 0, now = 0;
        if (!get(out, kAudioDevicePropertyNominalSampleRate, kAudioObjectPropertyScopeGlobal, &rate[0], 8) || !get(in, kAudioDevicePropertyNominalSampleRate, kAudioObjectPropertyScopeGlobal, &rate[1], 8) ||
            rate[0] != Rate || rate[1] != Rate) return no("the rate is not 48 kHz");
        if (!volume(out, &was, &muted)) return no("the volume cannot be read");
        printf("volume %.1f dB (slider %.0f %%), muted %u, the picture is turned by %.0f degrees\n", was, 100 * (1 - sqrtf(fmaxf(0, was / -48))), muted, CGDisplayRotation(CGMainDisplayID()));
        if (muted) return no("the sound is off");
        /* The tones make up for the slider. Should somebody pull it up in the middle, it takes a moment until they stop: from here on they are never louder in that moment than music is. */
        if (was < -20) return no("the slider of the volume is below a third: put it to about the middle");
        if (CGDisplayRotation(CGMainDisplayID()) == 180) return no("the picture is on its head, and then the speakers change places: turn the machine upright first");
        if (get(out, kAudioDevicePropertyDeviceIsRunningSomewhere, kAudioObjectPropertyScopeGlobal, &busy, 4) && busy) return no("something else is playing");
        /* The system asks the user, as for every program. Nothing is done without the answer. */
        AVAuthorizationStatus may = [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio];
        if (may == AVAuthorizationStatusNotDetermined) {
            printf("the system asks for the microphone\n"); fflush(stdout);
            [AVCaptureDevice requestAccessForMediaType:AVMediaTypeAudio completionHandler:^(BOOL yes) { (void)yes; }];
            for (int i = 0; i < 300 && (may = [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio]) == AVAuthorizationStatusNotDetermined; ++i) nap(0.2);
        }
        if (may != AVAuthorizationStatusAuthorized) return no("the microphone was not allowed");
        if (!volume(out, &was, &muted) || muted || !plan(&gPlan, was, brief)) return no("the volume is too low for this");
        gRoom = gPlan.frames + 2 * Rate;
        if (!(gTake = calloc(gRoom, 8))) return no("no memory");
        AudioDeviceIOProcID p = NULL, t = NULL;
        bool good = !AudioDeviceCreateIOProcID(in, takes, NULL, &t) && !AudioDeviceCreateIOProcID(out, plays, NULL, &p) && !AudioDeviceStart(in, t) && !AudioDeviceStart(out, p);
        nap(1.5);                               /* both run, with silence */
        atomic_store(&gPlaying, good);
        const double most = (double)gRoom / Rate + 5;
        const char *why = good ? NULL : "the devices do not start";
        const uint64_t begun = mach_absolute_time();
        uint32_t at[2] = {0}, had[2] = {0}; double since[2] = {0}, s = 0;
        for (; !why && atomic_load(&gTaken) < gRoom; ) {
            nap(0.01);
            s = seconds(mach_absolute_time() - begun);
            had[0] = atomic_load(&gPlayed); had[1] = atomic_load(&gTaken);
            for (int i = 0; i < 2; ++i) if (had[i] != at[i]) { at[i] = had[i]; since[i] = s; }
            /* Each has to come as fast as it is heard; what is lost cannot be measured with. */
            if (s - since[1] > 0.8) why = "the microphones stand still";
            else if (had[0] < gPlan.frames && s - since[0] > 0.8) why = "the speakers stand still";
            else if (s > 1 && had[1] < (s - 0.6) * Rate) why = "the microphones lose frames";
            else if (s > 1 && had[0] < gPlan.frames && had[0] < (s - 0.6) * Rate) why = "the speakers lose frames";
            if (atomic_load(&gGone)) why = "the devices have another form";
            if (!volume(out, &now, &muted) || fabsf(now - was) > 0.01f || muted) why = "the volume was changed, so it stopped";
            if (!why && s > most) why = "it took too long";
            if (why) atomic_store(&gPlaying, false);
        }
        if (p) { AudioDeviceStop(out, p); AudioDeviceDestroyIOProcID(out, p); }
        if (t) { AudioDeviceStop(in, t); AudioDeviceDestroyIOProcID(in, t); }
        if (why) { printf("after %.2f s: played %u frames, taken %u, each should have about %.0f\n", s, had[0], had[1], fmin(s * Rate, gRoom)); free(gTake); return no(why); }
        const Take take = {gTake, gRoom};
        report(&gPlan, &take, stdout);
        memset(gTake, 0, (size_t)gRoom * 8);
        free(gTake);
        printf("check done\n"); fflush(stdout);
    }
    return 0;
}
