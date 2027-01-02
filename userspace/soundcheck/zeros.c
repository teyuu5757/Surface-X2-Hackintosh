// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-1.2.0. Plays zeros on the Surface's speakers for two seconds, so that the sound plug-in looks at the values that it has been given. Nothing is heard and no microphone is touched.
#include <CoreAudio/CoreAudio.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
static OSStatus io(AudioObjectID d, const AudioTimeStamp *n, const AudioBufferList *in, const AudioTimeStamp *it, AudioBufferList *out, const AudioTimeStamp *ot, void *c)
{
    (void)d; (void)n; (void)in; (void)it; (void)ot; (void)c;
    for (UInt32 b = 0; b < out->mNumberBuffers; ++b) memset(out->mBuffers[b].mData, 0, out->mBuffers[b].mDataByteSize);
    return 0;
}
int main(void)
{
    CFStringRef uid = CFSTR("SurfaceAudio-Speakers");
    const AudioObjectPropertyAddress a = {kAudioHardwarePropertyTranslateUIDToDevice, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    AudioObjectID d = 0; UInt32 n = sizeof(d); AudioDeviceIOProcID p;
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, sizeof(uid), &uid, &n, &d) || !d) { printf("the Surface's own speakers are not there\n"); return 1; }
    if (AudioDeviceCreateIOProcID(d, io, NULL, &p) || AudioDeviceStart(d, p)) { printf("the speakers do not start\n"); return 1; }
    usleep(1800000);
    AudioDeviceStop(d, p); AudioDeviceDestroyIOProcID(d, p);
    return 0;
}
