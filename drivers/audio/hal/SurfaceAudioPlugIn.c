/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * CoreAudio HAL for Surface Pro 2076. Device property handlers, COM factory,
 * format, volume curve and S16 conversion adapted from Guoguang eaa3489
 * tools/stage1-kc/native-audio/hal/X1EAudioPlugIn.c, itself adapted from
 * UniXNU-sheng (hal/ShengAudioPlugIn.c, BSD-2-Clause-Patent).
 *
 * Output and input have distinct devices, IOKit connections and clocks.
 * Opening the speakers never maps the microphone or requests capture.
 */
#include <CoreAudio/AudioServerPlugIn.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <IOKit/IOKitLib.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/semaphore.h>
#include <math.h>
#include <os/log.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stddef.h>
#include <string.h>
#include <stdbool.h>
#include <time.h>
#include "../AudioAbi.h"
#include "FactorySound.h"
#include "Loudness.h"
#include "Voice.h"

enum {
    kPlugIn = kAudioObjectPlugInObject,
    kSpeakers = 2, kOutStream = 3, kInStream = 4,
    kOutVolume = 5, kOutMute = 6, kMicrophones = 7
};
#define kSpeakerUID "SurfaceAudio-Speakers"
#define kMicUID "SurfaceAudio-Microphones"
#define kModelUID "SurfaceAudio-X2"
static const Float64 kRate = M8_RATE;
static const UInt32 kZeroPeriod = M8_BEAT;
static const Float32 kMinDb      = -48.0f;

static AudioServerPlugInHostRef gHost = NULL;
static pthread_mutex_t          gLock = PTHREAD_MUTEX_INITIALIZER;
static atomic_uint              gRefs = 1;

typedef struct {
    io_connect_t connection;
    mach_vm_address_t address[M8RegionCount];
    const M8AudioStatus *status;
    M8AudioClient *client;
    int16_t *samples;
    uint64_t cursor;
    bool primed;                /* taking: enough is there to go on without a gap */
    atomic_uint users;
    atomic_bool copying;
    atomic_uint_fast64_t origin, seed;
} Device;
static Device gDevices[2];
static _Atomic(UInt32) gDirections;
static atomic_bool gReady;
static Loudness gLoudness;      /* these two: touched by the thread that plays, and before it starts */
static Voice gVoice;
static M8VoiceValues gValues;   /* what the driver says, as a whole */
static unsigned gWhy;           /* 0, or why it is not taken */
static unsigned gParts;         /* what works now, */
static M8VoiceValues gUsed;     /* and with which values */
static bool gOther;             /* something else is wanted: the sound is on its way down */
static Float32 gMatch = 1;      /* the old sound, turned down for a comparison; else 1 */
/* The speakers as their maker has tuned them (FactorySound.h). To look at the values and to work the filters out takes some milliseconds, which the thread that plays does not have: the helper does it, in the one of
 * the two that is not playing. Who may touch gMade, gSlot and that one: the helper while gAsked is set, and else the thread that plays, which alone sets it. StartIO may do both, for then nobody plays. */
static FactorySound gFactory[2];
static struct { uint32_t serial; unsigned why; } gMade;     /* the values that were looked at last, and 0 or why they are not taken */
static unsigned gSlot;          /* where the last good ones are */
static FactorySound *gPlays;    /* what is played with now, or none */
static atomic_bool gAsked;
static semaphore_t gAsk;
static bool gHelper;
static struct { uint32_t serial; bool crossed; } gMaker;    /* what the driver says: together with gValues */
static bool gNews;              /* it has said something new, and nothing has come of it yet */
static uint32_t gOf;            /* these two: as in gMaker, when what is played now began */
static bool gTurned;
static bool gEven;              /* for a comparison: not louder than the maker's sound */
static Float32 gDown = 1;       /* by so much it is turned down for that */
static uint64_t gThrough, gHeld;        /* frames, as the driver shows them: factoryFrames and factoryHeld */
static bool available(AudioObjectID deviceID) {
    return deviceID == kSpeakers ? (gDirections & (1u << M8Playback)) != 0 :
           deviceID == kMicrophones && (gDirections & (1u << M8Capture)) != 0;
}
static _Atomic(Float32) gVolume = 0.25f;
static _Atomic(Float32) gGain;
static atomic_bool gMuted;
static Float64 gHostTicksPerFrame;
/* Who has begun and has not asked for the time yet, one more than its number (GetZeroTimeStamp). */
enum { kNewcomers = 32 };
static _Atomic(UInt32) gNew[2][kNewcomers];
static pthread_once_t timebaseOnce = PTHREAD_ONCE_INIT;

static void initTimebase(void) {
    mach_timebase_info_data_t tb;
    if (mach_timebase_info(&tb) == KERN_SUCCESS && tb.numer && tb.denom)
        gHostTicksPerFrame = (1e9 / kRate) * (Float64)tb.denom / (Float64)tb.numer;
}

static Device *device(AudioObjectID o) {
    return o == kSpeakers ? &gDevices[M8Playback] :
           o == kMicrophones ? &gDevices[M8Capture] : NULL;
}

static kern_return_t call(Device *dev, uint32_t selector) {
    return IOConnectCallScalarMethod(dev->connection, selector, NULL, 0, NULL, NULL);
}

static void disconnectDevice(Device *dev) {
    if (!dev->connection) return;
    for (unsigned i = 0; i < M8RegionCount; ++i) {
        if (dev->address[i])
            IOConnectUnmapMemory64(dev->connection, i, mach_task_self(), dev->address[i]);
        dev->address[i] = 0;
    }
    IOServiceClose(dev->connection);
    dev->connection = 0;
    dev->status = NULL;
    dev->client = NULL;
    dev->samples = NULL;
}

static bool connectDevice(Device *dev, uint32_t direction) {
    io_service_t service = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching(M8_AUDIO_CLASS));
    if (!service) return false;
    kern_return_t result = IOServiceOpen(service, mach_task_self(), direction, &dev->connection);
    IOObjectRelease(service);
    if (result != KERN_SUCCESS) {
        dev->connection = 0;
        os_log_error(OS_LOG_DEFAULT, "SurfaceAudio: open dir=%u kr=0x%x", direction, result);
        return false;
    }
    for (unsigned i = 0; i < M8RegionCount; ++i) {
        mach_vm_size_t size = 0;
        IOOptionBits flags = kIOMapAnywhere;
        if (i == M8StatusPage || (i == M8Samples && direction == M8Capture)) flags |= kIOMapReadOnly;
        result = IOConnectMapMemory64(dev->connection, i, mach_task_self(), &dev->address[i], &size, flags);
        if (result != KERN_SUCCESS || !dev->address[i] ||
            size != (i == M8Samples ? M8_PCM_BYTES : M8_PAGE_BYTES)) {
            os_log_error(OS_LOG_DEFAULT, "SurfaceAudio: mapping dir=%u type=%u kr=0x%x", direction, i, result);
            disconnectDevice(dev);
            return false;
        }
    }
    const M8AudioStatus *s = (const M8AudioStatus *)(uintptr_t)dev->address[M8StatusPage];
    if (s->magic != M8_AUDIO_MAGIC || s->version != M8_AUDIO_ABI || s->direction != direction ||
        s->rate != M8_RATE || s->channels != M8_CHANNELS || s->period != M8_PERIOD ||
        s->capacity != M8_CAPACITY) {
        disconnectDevice(dev);
        return false;
    }
    dev->status = s;
    dev->client = (M8AudioClient *)(uintptr_t)dev->address[M8ClientPage];
    dev->samples = (int16_t *)(uintptr_t)dev->address[M8Samples];
    dev->cursor = 0;
    return true;
}

/* ---- Helpers ------------------------------------------------------------ */

static AudioStreamBasicDescription makeFormat(UInt32 channels) {
    AudioStreamBasicDescription f;
    memset(&f, 0, sizeof(f));
    f.mSampleRate       = kRate;
    f.mFormatID         = kAudioFormatLinearPCM;
    f.mFormatFlags      = kAudioFormatFlagIsFloat | kAudioFormatFlagsNativeEndian | kAudioFormatFlagIsPacked;
    f.mBytesPerPacket   = 4u * channels;
    f.mFramesPerPacket  = 1u;
    f.mBytesPerFrame    = 4u * channels;
    f.mChannelsPerFrame = channels;
    f.mBitsPerChannel   = 32u;
    return f;
}

static Float32 toDb(Float32 scalar) {
    const Float32 s = scalar < 0.0f ? 0.0f : (scalar > 1.0f ? 1.0f : scalar);
    const Float32 r = 1.0f - s;
    return kMinDb * r * r;
}

static Float32 toScalar(Float32 db) {
    if (db <= kMinDb) return 0.0f;
    if (db >= 0.0f)   return 1.0f;
    return 1.0f - sqrtf(db / kMinDb);
}

static Float32 volumeGain(Float32 volume) {
    return volume <= 0.0f ? 0.0f : powf(10.0f, toDb(volume) / 20.0f);
}

#define REPLY(type, value)                                                    \
    do {                                                                      \
        if (inDataSize < sizeof(type)) return kAudioHardwareBadPropertySizeError; \
        *(type *)outData = (value);                                           \
        *outDataSize = (UInt32)sizeof(type);                                  \
        return 0;                                                             \
    } while (0)

#define REPLY_STR(text) REPLY(CFStringRef, CFSTR(text))

/* ---- IUnknown ----------------------------------------------------------- */

static HRESULT QueryInterface(void *self, REFIID uuid, LPVOID *out);

static ULONG AddRef(void *self) {
    (void)self;
    return atomic_fetch_add(&gRefs, 1) + 1;
}

static ULONG Release(void *self) {
    (void)self;
    unsigned count = atomic_load(&gRefs);
    while (count && !atomic_compare_exchange_weak(&gRefs, &count, count - 1u)) {}
    return count ? count - 1u : 0;
}

/* The driver shows itself when the audio processor runs, which may be after this plug-in has been asked for its devices. */
static void appeared(void *context, io_iterator_t found) {
    (void)context;
    UInt32 directions = gDirections;
    for (io_service_t service; (service = IOIteratorNext(found)); IOObjectRelease(service)) {
        CFTypeRef value = IORegistryEntryCreateCFProperty(service, CFSTR(M8_AUDIO_DIRECTIONS), kCFAllocatorDefault, 0);
        SInt32 bits = 0;
        if (value && CFGetTypeID(value) == CFNumberGetTypeID() &&
            CFNumberGetValue((CFNumberRef)value, kCFNumberSInt32Type, &bits) && bits > 0 && bits <= 3)
            directions = (UInt32)bits;
        if (value) CFRelease(value);
    }
    if (directions == gDirections) return;
    gDirections = directions;
    const AudioObjectPropertyAddress changed[2] = {
        {kAudioPlugInPropertyDeviceList, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain},
        {kAudioObjectPropertyOwnedObjects, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain}};
    if (gHost && gReady) gHost->PropertiesChanged(gHost, kPlugIn, 2, changed);
}

static OSStatus Initialize(AudioServerPlugInDriverRef d, AudioServerPlugInHostRef host) {
    (void)d;
    gHost = host;
    gGain = volumeGain(gVolume);
    static IONotificationPortRef port;
    static io_iterator_t found;
    if (!port && (port = IONotificationPortCreate(kIOMainPortDefault))) {
        IONotificationPortSetDispatchQueue(port, dispatch_queue_create("surface.audio.driver", DISPATCH_QUEUE_SERIAL));
        if (IOServiceAddMatchingNotification(port, kIOFirstMatchNotification, IOServiceMatching(M8_AUDIO_CLASS), appeared, NULL, &found) == KERN_SUCCESS)
            appeared(NULL, found);
    }
    gReady = true;
    return 0;
}

static OSStatus CreateDevice(AudioServerPlugInDriverRef d, CFDictionaryRef desc,
                             const AudioServerPlugInClientInfo *c, AudioObjectID *o) {
    (void)d; (void)desc; (void)c; (void)o;
    return kAudioHardwareUnsupportedOperationError;
}

static OSStatus DestroyDevice(AudioServerPlugInDriverRef d, AudioObjectID o) {
    (void)d; (void)o;
    return kAudioHardwareUnsupportedOperationError;
}

static OSStatus AddDeviceClient(AudioServerPlugInDriverRef d, AudioObjectID o,
                                const AudioServerPlugInClientInfo *c) {
    (void)d; (void)o; (void)c;
    return 0;
}

static OSStatus RemoveDeviceClient(AudioServerPlugInDriverRef d, AudioObjectID o,
                                   const AudioServerPlugInClientInfo *c) {
    (void)d; (void)o; (void)c;
    return 0;
}

static OSStatus PerformDeviceConfigurationChange(AudioServerPlugInDriverRef d, AudioObjectID o,
                                                 UInt64 a, void *i) {
    (void)d; (void)o; (void)a; (void)i;
    return 0;
}

static OSStatus AbortDeviceConfigurationChange(AudioServerPlugInDriverRef d, AudioObjectID o,
                                               UInt64 a, void *i) {
    (void)d; (void)o; (void)a; (void)i;
    return 0;
}

/* ---- Properties --------------------------------------------------------- */

static OSStatus GetPropertyData(AudioServerPlugInDriverRef d, AudioObjectID o, pid_t pid,
                                const AudioObjectPropertyAddress *a, UInt32 qs, const void *q,
                                UInt32 inDataSize, UInt32 *outDataSize, void *outData);

static OSStatus GetPropertyDataSize(AudioServerPlugInDriverRef d, AudioObjectID o, pid_t pid,
                                    const AudioObjectPropertyAddress *a, UInt32 qs, const void *q,
                                    UInt32 *size) {
    if (!a || !size) return kAudioHardwareIllegalOperationError;
    _Alignas(16) UInt8 scratch[1024] = {0};
    UInt32 written = 0;
    OSStatus r = GetPropertyData(d, o, pid, a, qs, q, sizeof(scratch), &written, scratch);
    if (r == 0) *size = written;
    return r;
}

static Boolean HasProperty(AudioServerPlugInDriverRef d, AudioObjectID o, pid_t pid,
                           const AudioObjectPropertyAddress *a) {
    UInt32 size = 0;
    return GetPropertyDataSize(d, o, pid, a, 0, NULL, &size) == 0;
}

static OSStatus IsPropertySettable(AudioServerPlugInDriverRef d, AudioObjectID o, pid_t pid,
                                   const AudioObjectPropertyAddress *a, Boolean *out) {
    if (!a || !out) return kAudioHardwareIllegalOperationError;
    *out = (o == kOutVolume && (a->mSelector == kAudioLevelControlPropertyScalarValue ||
                                a->mSelector == kAudioLevelControlPropertyDecibelValue)) ||
           (o == kOutMute   &&  a->mSelector == kAudioBooleanControlPropertyValue) ||
           ((o == kOutStream || o == kInStream) &&
            (a->mSelector == kAudioStreamPropertyVirtualFormat ||
             a->mSelector == kAudioStreamPropertyPhysicalFormat)) ||
           (device(o) && a->mSelector == kAudioDevicePropertyNominalSampleRate);
    return HasProperty(d, o, pid, a) ? 0 : kAudioHardwareUnknownPropertyError;
}

static OSStatus SetPropertyData(AudioServerPlugInDriverRef d, AudioObjectID o, pid_t pid,
                                const AudioObjectPropertyAddress *a, UInt32 qs, const void *q,
                                UInt32 size, const void *data) {
    (void)d; (void)pid; (void)qs; (void)q;
    if (!a || !data) return kAudioHardwareIllegalOperationError;
    if (o == kOutVolume && size >= sizeof(Float32)) {
        Float32 v = *(const Float32 *)data;
        if (!isfinite(v)) return kAudioHardwareIllegalOperationError;
        if (a->mSelector == kAudioLevelControlPropertyDecibelValue) {
            v = toScalar(v);
        } else if (a->mSelector != kAudioLevelControlPropertyScalarValue) {
            return kAudioHardwareUnknownPropertyError;
        }
        const Float32 clamped = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
        pthread_mutex_lock(&gLock);
        const Boolean changedVal = (clamped != gVolume);
        gVolume = clamped;
        gGain = volumeGain(clamped);
        pthread_mutex_unlock(&gLock);
        if (changedVal && gHost) {
            AudioObjectPropertyAddress changed[2] = {
                {kAudioLevelControlPropertyScalarValue,  kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain},
                {kAudioLevelControlPropertyDecibelValue, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain}
            };
            gHost->PropertiesChanged(gHost, kOutVolume, 2, changed);
        }
        return 0;
    }
    if (o == kOutMute && a->mSelector == kAudioBooleanControlPropertyValue && size >= sizeof(UInt32)) {
        const Boolean newMuted = (*(const UInt32 *)data) != 0;
        const Boolean changedVal = atomic_exchange(&gMuted, newMuted) != newMuted;
        if (changedVal && gHost) {
            AudioObjectPropertyAddress changed = {
                kAudioBooleanControlPropertyValue, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain
            };
            gHost->PropertiesChanged(gHost, kOutMute, 1, &changed);
        }
        return 0;
    }
    if ((o == kOutStream || o == kInStream) &&
        (a->mSelector == kAudioStreamPropertyVirtualFormat || a->mSelector == kAudioStreamPropertyPhysicalFormat)) {
        const AudioStreamBasicDescription *f = (const AudioStreamBasicDescription *)data;
        const AudioStreamBasicDescription allowed = makeFormat(M8_CHANNELS);
        return (size == sizeof(*f) && !memcmp(f, &allowed, sizeof(allowed))) ?
            0 : kAudioDeviceUnsupportedFormatError;
    }
    if (device(o) && a->mSelector == kAudioDevicePropertyNominalSampleRate) {
        return (size >= sizeof(Float64) && *(const Float64 *)data == kRate) ? 0 : kAudioDeviceUnsupportedFormatError;
    }
    return kAudioHardwareUnknownPropertyError;
}

static UInt32 ownedObjects(AudioObjectID o, AudioObjectPropertyScope scope, AudioObjectID *list) {
    if (o == kMicrophones && scope != kAudioObjectPropertyScopeOutput) {
        list[0] = kInStream;
        return 1;
    }
    if (o == kSpeakers && scope != kAudioObjectPropertyScopeInput) {
        list[0] = kOutStream;
        list[1] = kOutVolume;
        list[2] = kOutMute;
        return 3;
    }
    return 0;
}

static OSStatus GetPropertyData(AudioServerPlugInDriverRef d, AudioObjectID o, pid_t pid,
                                const AudioObjectPropertyAddress *a, UInt32 qs, const void *q,
                                UInt32 inDataSize, UInt32 *outDataSize, void *outData) {
    (void)d; (void)pid;
    if (!a || !outDataSize || (!outData && inDataSize)) return kAudioHardwareIllegalOperationError;
    const AudioObjectPropertySelector s = a->mSelector;

    if (o >= kPlugIn && o <= kMicrophones &&
        (s == kAudioObjectPropertyCustomPropertyInfoList ||
         (o == kPlugIn && (s == kAudioPlugInPropertyBoxList || s == kAudioPlugInPropertyClockDeviceList)))) {
        *outDataSize = 0;
        return 0;
    }

    switch (o) {
    case kPlugIn:
        switch (s) {
        case kAudioObjectPropertyBaseClass:        REPLY(AudioClassID, kAudioObjectClassID);
        case kAudioObjectPropertyClass:            REPLY(AudioClassID, kAudioPlugInClassID);
        case kAudioObjectPropertyOwner:            REPLY(AudioObjectID, kAudioObjectUnknown);
        case kAudioObjectPropertyManufacturer:     REPLY_STR("Surface Audio");
        case kAudioPlugInPropertyResourceBundle:   REPLY_STR("");
        case kAudioObjectPropertyOwnedObjects:
        case kAudioPlugInPropertyDeviceList: {
            AudioObjectID ids[2];
            UInt32 n = 0;
            if (available(kSpeakers)) ids[n++] = kSpeakers;
            if (available(kMicrophones)) ids[n++] = kMicrophones;
            if (n > inDataSize / sizeof(ids[0])) n = inDataSize / sizeof(ids[0]);
            if (n) memcpy(outData, ids, n * sizeof(ids[0]));
            *outDataSize = n * (UInt32)sizeof(ids[0]);
            return 0;
        }
        case kAudioPlugInPropertyTranslateUIDToDevice: {
            CFStringRef uid = qs == sizeof(CFStringRef) && q ? *(const CFStringRef *)q : NULL;
            AudioObjectID id = kAudioObjectUnknown;
            if (uid) {
                if (available(kSpeakers) && CFEqual(uid, CFSTR(kSpeakerUID))) id = kSpeakers;
                if (available(kMicrophones) && CFEqual(uid, CFSTR(kMicUID))) id = kMicrophones;
            }
            REPLY(AudioObjectID, id);
        }
        default: return kAudioHardwareUnknownPropertyError;
        }

    case kSpeakers:
    case kMicrophones: {
        const bool output = o == kSpeakers;
        const bool matchingScope = a->mScope == kAudioObjectPropertyScopeGlobal ||
            a->mScope == (output ? kAudioObjectPropertyScopeOutput : kAudioObjectPropertyScopeInput);
        switch (s) {
        case kAudioObjectPropertyBaseClass:                  REPLY(AudioClassID, kAudioObjectClassID);
        case kAudioObjectPropertyClass:                      REPLY(AudioClassID, kAudioDeviceClassID);
        case kAudioObjectPropertyOwner:                      REPLY(AudioObjectID, kPlugIn);
        case kAudioObjectPropertyName:
            REPLY(CFStringRef, output ? CFSTR("Surface Speakers") : CFSTR("Surface Microphones"));
        case kAudioObjectPropertyManufacturer:               REPLY_STR("Surface Audio");
        case kAudioDevicePropertyDeviceUID:
            REPLY(CFStringRef, output ? CFSTR(kSpeakerUID) : CFSTR(kMicUID));
        case kAudioDevicePropertyModelUID:                   REPLY_STR(kModelUID);
        case kAudioObjectPropertyModelName:                  REPLY_STR("Surface Built-in Audio");
        case kAudioObjectPropertyFirmwareVersion:            REPLY_STR("1.0");
        case kAudioObjectPropertyIdentify:                   REPLY(UInt32, 0);
        case kAudioObjectPropertyElementName:                REPLY_STR("");
        case kAudioDevicePropertyTransportType:              REPLY(UInt32, kAudioDeviceTransportTypeBuiltIn);
        case kAudioDevicePropertyRelatedDevices:             REPLY(AudioObjectID, o);
        case kAudioDevicePropertyClockDomain:                REPLY(UInt32, 0);
        case kAudioDevicePropertyDeviceIsAlive:              REPLY(UInt32, available(o));
        case kAudioDevicePropertyDeviceIsRunning:            REPLY(UInt32, device(o)->users > 0);
        case kAudioDevicePropertyDeviceCanBeDefaultDevice:   REPLY(UInt32, matchingScope);
        case kAudioDevicePropertyDeviceCanBeDefaultSystemDevice: REPLY(UInt32, output && matchingScope);
        // Proposed pipeline depth in samples, pending real hardware timing.
        case kAudioDevicePropertyLatency:                    REPLY(UInt32, o == kSpeakers ? 5u * M8_PERIOD + kAhead : 2u * M8_PERIOD);
        case kAudioDevicePropertySafetyOffset:               REPLY(UInt32, 2u * M8_PERIOD);
        case kAudioDevicePropertyNominalSampleRate:          REPLY(Float64, kRate);
        case kAudioDevicePropertyAvailableNominalSampleRates: {
            AudioValueRange r = {kRate, kRate};
            REPLY(AudioValueRange, r);
        }
        case kAudioDevicePropertyIsHidden:                   REPLY(UInt32, 0);
        case kAudioDevicePropertyZeroTimeStampPeriod:        REPLY(UInt32, kZeroPeriod);
        case kAudioDevicePropertyClockIsStable:              REPLY(UInt32, 0);      // see GetZeroTimeStamp
        case kAudioDevicePropertyClockAlgorithm:             REPLY(UInt32, kAudioDeviceClockAlgorithmSimpleIIR);
        case kAudioDevicePropertyPreferredChannelsForStereo: {
            if (inDataSize < 2u * sizeof(UInt32)) return kAudioHardwareBadPropertySizeError;
            ((UInt32 *)outData)[0] = 1u;
            ((UInt32 *)outData)[1] = 2u;
            *outDataSize = (UInt32)(2u * sizeof(UInt32));
            return 0;
        }
        case kAudioDevicePropertyPreferredChannelLayout: {
            const UInt32 ch = M8_CHANNELS;
            const UInt32 bytes = (UInt32)(offsetof(AudioChannelLayout, mChannelDescriptions) +
                                          ch * sizeof(AudioChannelDescription));
            if (inDataSize < bytes) return kAudioHardwareBadPropertySizeError;
            AudioChannelLayout *l = (AudioChannelLayout *)outData;
            memset(l, 0, bytes);
            l->mChannelLayoutTag = kAudioChannelLayoutTag_UseChannelDescriptions;
            l->mNumberChannelDescriptions = ch;
            l->mChannelDescriptions[0].mChannelLabel = (ch == 1u) ? kAudioChannelLabel_Mono : kAudioChannelLabel_Left;
            if (ch >= 2u) l->mChannelDescriptions[1].mChannelLabel = kAudioChannelLabel_Right;
            *outDataSize = bytes;
            return 0;
        }
        case kAudioObjectPropertyOwnedObjects:
        case kAudioDevicePropertyStreams:
        case kAudioObjectPropertyControlList: {
            AudioObjectID list[4];
            UInt32 n = ownedObjects(o, a->mScope, list), out = 0;
            for (UInt32 i = 0; i < n; ++i) {
                const Boolean isCtrl = (list[i] == kOutVolume || list[i] == kOutMute);
                if (s == kAudioDevicePropertyStreams && isCtrl) continue;
                if (s == kAudioObjectPropertyControlList && !isCtrl) continue;
                if ((out + 1u) * sizeof(AudioObjectID) > inDataSize) break;
                ((AudioObjectID *)outData)[out++] = list[i];
            }
            *outDataSize = out * (UInt32)sizeof(AudioObjectID);
            return 0;
        }
        default: return kAudioHardwareUnknownPropertyError;
        }
    }

    case kOutStream:
    case kInStream: {
        const UInt32 ch = M8_CHANNELS;
        switch (s) {
        case kAudioObjectPropertyBaseClass:        REPLY(AudioClassID, kAudioObjectClassID);
        case kAudioObjectPropertyClass:            REPLY(AudioClassID, kAudioStreamClassID);
        case kAudioObjectPropertyOwner:            REPLY(AudioObjectID, o == kInStream ? kMicrophones : kSpeakers);
        case kAudioObjectPropertyName:
            if (o == kOutStream) REPLY_STR("Surface Speakers");
            REPLY_STR("Surface Microphones");
        case kAudioObjectPropertyOwnedObjects:     *outDataSize = 0; return 0;
        case kAudioStreamPropertyIsActive:         REPLY(UInt32, 1);
        case kAudioStreamPropertyDirection:        REPLY(UInt32, o == kInStream ? 1u : 0u);
        case kAudioStreamPropertyTerminalType:
            REPLY(UInt32, o == kOutStream ? kAudioStreamTerminalTypeSpeaker : kAudioStreamTerminalTypeMicrophone);
        case kAudioStreamPropertyStartingChannel:  REPLY(UInt32, 1);
        case kAudioStreamPropertyLatency:          REPLY(UInt32, 0);
        case kAudioStreamPropertyVirtualFormat:
        case kAudioStreamPropertyPhysicalFormat:   REPLY(AudioStreamBasicDescription, makeFormat(ch));
        case kAudioStreamPropertyAvailableVirtualFormats:
        case kAudioStreamPropertyAvailablePhysicalFormats: {
            AudioStreamRangedDescription r = {makeFormat(ch), {kRate, kRate}};
            REPLY(AudioStreamRangedDescription, r);
        }
        default: return kAudioHardwareUnknownPropertyError;
        }
    }

    case kOutVolume:
        switch (s) {
        case kAudioObjectPropertyBaseClass:        REPLY(AudioClassID, kAudioLevelControlClassID);
        case kAudioObjectPropertyClass:            REPLY(AudioClassID, kAudioVolumeControlClassID);
        case kAudioObjectPropertyOwner:            REPLY(AudioObjectID, kSpeakers);
        case kAudioObjectPropertyOwnedObjects:     *outDataSize = 0; return 0;
        case kAudioControlPropertyScope:           REPLY(AudioObjectPropertyScope, kAudioObjectPropertyScopeOutput);
        case kAudioControlPropertyElement:         REPLY(AudioObjectPropertyElement, kAudioObjectPropertyElementMain);
        case kAudioLevelControlPropertyScalarValue:  REPLY(Float32, gVolume);
        case kAudioLevelControlPropertyDecibelValue: REPLY(Float32, toDb(gVolume));
        case kAudioLevelControlPropertyDecibelRange: {
            AudioValueRange r = {kMinDb, 0.0};
            REPLY(AudioValueRange, r);
        }
        case kAudioLevelControlPropertyConvertScalarToDecibels:
            if (inDataSize < sizeof(Float32)) return kAudioHardwareBadPropertySizeError;
            *(Float32 *)outData = toDb(*(Float32 *)outData);
            *outDataSize = (UInt32)sizeof(Float32);
            return 0;
        case kAudioLevelControlPropertyConvertDecibelsToScalar:
            if (inDataSize < sizeof(Float32)) return kAudioHardwareBadPropertySizeError;
            *(Float32 *)outData = toScalar(*(Float32 *)outData);
            *outDataSize = (UInt32)sizeof(Float32);
            return 0;
        default: return kAudioHardwareUnknownPropertyError;
        }

    case kOutMute:
        switch (s) {
        case kAudioObjectPropertyBaseClass:        REPLY(AudioClassID, kAudioBooleanControlClassID);
        case kAudioObjectPropertyClass:            REPLY(AudioClassID, kAudioMuteControlClassID);
        case kAudioObjectPropertyOwner:            REPLY(AudioObjectID, kSpeakers);
        case kAudioObjectPropertyOwnedObjects:     *outDataSize = 0; return 0;
        case kAudioControlPropertyScope:           REPLY(AudioObjectPropertyScope, kAudioObjectPropertyScopeOutput);
        case kAudioControlPropertyElement:         REPLY(AudioObjectPropertyElement, kAudioObjectPropertyElementMain);
        case kAudioBooleanControlPropertyValue:    REPLY(UInt32, gMuted ? 1u : 0u);
        default: return kAudioHardwareUnknownPropertyError;
        }

    default:
        return kAudioHardwareBadObjectError;
    }
}

/* ---- The speakers' sound (Voice.h) --------------------------------------- */

/* What works, and with which values, if the driver has said something new. True: it has. */
static bool voiceNews(Device *dev, bool first) {
    const M8VoiceValues *from = (const M8VoiceValues *)(const void *)((const uint8_t *)dev->status + M8VoiceAt);
    for (unsigned i = 0; i < 4; ++i) {
        const uint32_t turn = M8_LOAD(&from->turn);
        if (!first && turn == gValues.turn) return false;
        if (turn & 1u) continue;
        M8VoiceValues now;
        struct { uint32_t serial, bytes, crossed, none; } maker;
        memcpy(&now, from, sizeof(now));
        memcpy(&maker, (const uint8_t *)dev->status + M8FactoryAt, sizeof(maker));
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (turn != __atomic_load_n(&from->turn, __ATOMIC_RELAXED)) continue;
        now.turn = turn;
        gValues = now;
        gMaker.serial = maker.serial;
        gMaker.crossed = maker.crossed;
        gWhy = now.serial ? voice_refuse(&now) : VoiceFine;
        __atomic_store_n(&dev->client->voiceWhy, gWhy, __ATOMIC_RELEASE);
        M8_STORE(&dev->client->voiceSerial, now.serial);
        return true;
    }
    return false;                       /* just being written: with the next piece, and until then all stays as it is */
}
/* Looks at the maker's values in the page, unless it has already, and works the filters out. Under gLock, by a thread that may wait. */
static void factoryLook(Device *dev) {
    _Static_assert(sizeof(FactoryValues) <= M8FactoryRoom, "there is room for them");
    const M8VoiceValues *turns = (const M8VoiceValues *)(const void *)((const uint8_t *)dev->status + M8VoiceAt);
    const M8FactoryValues *from = (const M8FactoryValues *)(const void *)((const uint8_t *)dev->status + M8FactoryAt);
    for (unsigned i = 0; i < 20; ++i) {
        const struct timespec wait = {0, 1000000};
        const uint32_t turn = M8_LOAD(&turns->turn);
        M8FactoryValues now;
        memcpy(&now, from, sizeof(now));
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if ((turn & 1u) || turn != __atomic_load_n(&turns->turn, __ATOMIC_RELAXED)) { nanosleep(&wait, NULL); continue; }
        if (now.serial && now.serial != gMade.serial) {
            gMade.why = factory_check(now.values, now.bytes < M8FactoryRoom ? now.bytes : M8FactoryRoom);
            if (!gMade.why) {
                FactoryValues v;
                memcpy(&v, now.values, sizeof(v));
                gSlot = gPlays == &gFactory[0];
                factory_prepare(&gFactory[gSlot], &v);
            }
        }
        gMade.serial = now.serial;
        __atomic_store_n(&dev->client->factoryWhy, now.serial ? gMade.why : 0, __ATOMIC_RELEASE);
        M8_STORE(&dev->client->factorySerial, now.serial);
        return;
    }
}
static void *factoryHelps(void *none) {
    (void)none;
    pthread_setname_np("SurfaceAudio values");
    for (;;) {
        if (semaphore_wait(gAsk) != KERN_SUCCESS) continue;
        pthread_mutex_lock(&gLock);
        if (atomic_load(&gAsked)) {
            if (gDevices[M8Playback].status) factoryLook(&gDevices[M8Playback]);
            atomic_store(&gAsked, false);
        }
        pthread_mutex_unlock(&gLock);
    }
    return NULL;
}
/* True: the helper is not done with the values that the driver has now. By the thread that plays. */
static bool factoryWaits(void) {
    if (atomic_load(&gAsked)) return true;
    if (!gMaker.serial || gMaker.serial == gMade.serial || !gHelper) return false;
    atomic_store(&gAsked, true);
    (void)semaphore_signal(gAsk);       /* the one call into the system on this thread, once for each new set of values */
    return true;
}
/* Before anybody plays. */
static void factoryBegins(Device *dev) {
    pthread_t thread;
    if (!gHelper && (gAsk || semaphore_create(mach_task_self(), &gAsk, SYNC_POLICY_FIFO, 0) == KERN_SUCCESS) && !pthread_create(&thread, NULL, factoryHelps, NULL)) { gHelper = true; (void)pthread_detach(thread); }
    atomic_store(&gAsked, false);
    gPlays = NULL;
    factoryLook(dev);
}
/* How loud the other sound is, reckoned as in factory_prepare(): the old one is 1. */
static double voiceLoud(const Voice *v) {
    double sum = 0;
    for (unsigned k = 0; v->parts & M8VoiceBends && k < kFactoryPlaces; ++k) {
        const double c1 = cos(2 * 3.14159265358979 * factory_place(k) / kRate), c2 = 2 * c1 * c1 - 1;
        Pair power = v->side * v->side;
        for (unsigned i = 0; i < v->bends; ++i) power *= section_power(&v->bend[i], c1, c2);
        sum += factory_weight(k) * (power[0] + power[1]) / 2;
    }
    return v->parts & M8VoiceBends ? sqrt(sum) : 1;
}

/* What is to work. Values that are refused switch all of it off, and without values there are none. */
static unsigned voiceWanted(void) {
    const unsigned parts = gValues.parts & M8VoiceAll;
    if (gValues.parts & M8VoiceFactory) return gMaker.serial && gMaker.serial == gMade.serial && !gMade.why ? gValues.parts & (M8VoiceFactory | M8VoiceRound) : 0;
    return gWhy ? 0 : gValues.serial ? parts : parts & ~(unsigned)(M8VoiceBends | M8VoiceMatch);
}
static void voiceTurn(void) {
    gParts = voiceWanted();
    gUsed = gValues;
    gOther = false;
    gMatch = gParts & M8VoiceMatch ? powf(10, (Float32)gValues.old100 / 2000) : 1;
    loudness_reset(&gLoudness);
    voice_turn(&gVoice, gParts & (M8VoiceBends | M8VoiceBands), gValues.serial && !gWhy ? &gValues : NULL);
    gPlays = gParts & M8VoiceFactory ? &gFactory[gSlot] : NULL;
    gTurned = gMaker.crossed;
    gOf = gMaker.serial;
    if (gPlays) factory_reset(gPlays);
    gEven = gValues.parts & M8VoiceEven;
    gDown = 1;
    if (gEven && !gPlays && gMaker.serial && gMaker.serial == gMade.serial && !gMade.why) {
        const double down = gFactory[gSlot].loud / voiceLoud(&gVoice);
        if (down < 1) gDown = (Float32)down;
    }
}
static void voiceRun(Float32 *pcm, UInt32 frames) {
    const Float32 volume = gMuted ? 0.0f : gGain;
    if (gPlays) { factory_run(gPlays, pcm, frames, volume, gTurned); gThrough += frames; if (factory_holds(gPlays)) gHeld += frames; }
    else if (gVoice.parts) voice_run(&gVoice, pcm, frames, volume); else loudness_run(&gLoudness, pcm, frames, volume * gMatch);
    for (UInt32 i = 0; gDown < 1 && i < 2 * frames; ++i) pcm[i] *= gDown;
}
/* Whether that is another sound than the one that plays: other filters or limiters, or for a comparison another loudness. */
static bool voiceOther(unsigned wanted) {
    const unsigned chain = wanted & (M8VoiceBends | M8VoiceBands);
    if (!(wanted & M8VoiceFactory) != !gPlays) return true;
    if (gPlays) return gMaker.serial != gOf || gMaker.crossed != gTurned;
    if (!(gValues.parts & M8VoiceEven) != !gEven || (gEven && gMaker.serial != gOf)) return true;
    return chain != gVoice.parts || ((wanted ^ gParts) & M8VoiceMatch && !chain) || (chain && memcmp(gValues.way, gUsed.way, sizeof(gUsed) - offsetof(M8VoiceValues, way)));
}
/* The speakers' sound, in place. Only what changes the filters or the limiters is a change; the rest goes on without a break. */
static void voicePlay(Device *dev, Float32 *pcm, UInt32 frames) {
    if (voiceNews(dev, false)) gNews = true;
    /* Until the helper is done all stays as it is; and should the sound be down already, it stays down. */
    const bool waits = factoryWaits();
    if (gNews && !waits) {
        const unsigned wanted = voiceWanted();
        gNews = false;
        gOther = voiceOther(wanted);
        if (!gOther) gParts = wanted;
    }
    UInt32 done = 0;
    if (gOther) {
        done = gVoice.fade < frames ? gVoice.fade : frames;
        voiceRun(pcm, done);
        voice_leave(&gVoice, pcm, done);
        if (!gVoice.fade && waits) { memset(pcm + 2u * done, 0, (frames - done) * 2u * sizeof(*pcm)); return; }
        if (!gVoice.fade) voiceTurn();
    }
    voiceRun(pcm + 2u * done, frames - done);
    voice_fade(&gVoice, pcm + 2u * done, frames - done);
}

/* ---- IO lifecycle & realtime mix/capture -------------------------------- */

/* For one that begins, or has ended: the table of those that are to be told of two beats. Without a place in it one waits for the next beat. */
static void newcomer(const Device *dev, UInt32 client, bool begins) {
    _Atomic(UInt32) *list = gNew[dev - gDevices];
    for (unsigned i = 0; i < kNewcomers; ++i) { UInt32 is = client + 1u; atomic_compare_exchange_strong(&list[i], &is, 0u); }
    for (unsigned i = 0; begins && i < kNewcomers; ++i) { UInt32 none = 0; if (atomic_compare_exchange_strong(&list[i], &none, client + 1u)) return; }
}

static OSStatus StartIO(AudioServerPlugInDriverRef d, AudioObjectID o, UInt32 client) {
    (void)d;
    Device *dev = device(o);
    if (!dev || !available(o)) return kAudioHardwareBadObjectError;
    pthread_mutex_lock(&gLock);
    OSStatus r = 0;
    if (dev->users == 0) {
        // If a prior stop had to defer unmapping, never reuse a live mapping.
        if (atomic_load(&dev->copying)) {
            pthread_mutex_unlock(&gLock);
            return kAudioHardwareNotRunningError;
        }
        disconnectDevice(dev);
        if (!connectDevice(dev, o == kMicrophones ? M8Capture : M8Playback) ||
            call(dev, M8Start) != KERN_SUCCESS || !M8_LOAD(&dev->status->running) ||
            M8_LOAD(&dev->status->fault)) {
            disconnectDevice(dev);
            r = kAudioHardwareNotRunningError;
        } else {
            dev->primed = false;
            if (o == kSpeakers) {
                memset(&gValues, 0, sizeof(gValues));
                gValues.turn = 1;               /* no finished piece has an odd number: should it just be written now, the next look takes it */
                gWhy = VoiceFine;
                gMaker.serial = 0;
                (void)voiceNews(dev, true);
                factoryBegins(dev);
                gNews = false;
                voiceTurn();
                gVoice.fade = kFade;
            }
            dev->seed++;
        }
    } else if (dev->users == UINT32_MAX || M8_LOAD(&dev->status->fault)) {
        r = kAudioHardwareNotRunningError;
    }
    if (!r) { dev->users++; newcomer(dev, client, true); }
    pthread_mutex_unlock(&gLock);
    return r;
}

static OSStatus StopIO(AudioServerPlugInDriverRef d, AudioObjectID o, UInt32 client) {
    (void)d;
    Device *dev = device(o);
    if (!dev) return kAudioHardwareBadObjectError;
    pthread_mutex_lock(&gLock);
    newcomer(dev, client, false);
    OSStatus r = 0;
    if (dev->users && --dev->users == 0) {
        // No lock or system call on the RT side. Only the control thread
        // waits for a bounded copy in progress before tearing down the maps.
        const struct timespec wait = {0, 100000};
        for (unsigned i = 0; i < 200 && atomic_load(&dev->copying); ++i)
            nanosleep(&wait, NULL);
        // Revoke the hardware even if a final HAL callback stalled. Defer
        // unmapping in that case until the next control-thread start.
        if (call(dev, M8Stop) != KERN_SUCCESS) r = kAudioHardwareNotRunningError;
        if (!atomic_load(&dev->copying)) disconnectDevice(dev);
        else r = kAudioHardwareNotRunningError;
    }
    pthread_mutex_unlock(&gLock);
    return r;
}

/* macOS 27.3 has 24 MHz written into its sound service as the beat of every Mac's clock (AudioGetHostClockFrequency; HALS_IOClock, read in macOS 27.2's). This machine's beats with 19.2 MHz. So until
 * the service has reckoned a rate from our beats, it takes the sound for a fifth slower than it is, and it reckons with 0.8 of that from then on, which is right.
 *
 * How it gets there depends on kAudioDevicePropertyClockIsStable. With 1, as until 27.3-1.1.24, it begins with its own idea and comes nearer with each beat; but a beat that comes more than 2 ms sooner
 * than it has reckoned by then ends the clock, and all begins anew. With the microphones that happened every fourth beat, for good: 18 % of what they took was lost [measured, 27.3-1.1.24]. With the
 * speakers the first beat came too early because of another fault (SurfaceAudio.cpp, change), and that saved them: only in the first second of each sound nothing came for 62 ms [measured].
 * With 0 it waits for two beats, takes the rate from these, and is never so strict. Two beats would be up to 0.6 s. So whoever begins is told of the beat before the last one first, and a moment later (it
 * asks every 2.5 ms) of the last one. CLIENT is the same number in StartIO and here, another one for each that plays. */
static OSStatus GetZeroTimeStamp(AudioServerPlugInDriverRef d, AudioObjectID o, UInt32 client,
                                 Float64 *sampleTime, UInt64 *hostTime, UInt64 *seed) {
    (void)d;
    Device *dev = device(o);
    if (!dev || !sampleTime || !hostTime || !seed) return kAudioHardwareBadObjectError;
    if (!dev->users || gHostTicksPerFrame <= 0) return kAudioHardwareNotRunningError;
    /* The beat of the sound itself, which the driver has evened out: the processor's clock is not the computer's. */
    const uint64_t generation = dev->seed;
    const M8AudioStatus *s = dev->status;
    if (!s || !M8_LOAD(&s->running)) return kAudioHardwareNotRunningError;
    for (unsigned i = 0; i < 100; ++i) {
        const uint32_t turn = M8_LOAD(&s->beatTurn);
        const uint64_t frames = s->beatFrames, time = s->beatTime;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if ((turn & 1u) || turn != __atomic_load_n(&s->beatTurn, __ATOMIC_RELAXED)) continue;
        *sampleTime = (Float64)(frames + M8_BEAT);
        *hostTime = time;
        for (unsigned n = 0; n < kNewcomers; ++n) {
            UInt32 is = client + 1u;
            if (atomic_load_explicit(&gNew[dev - gDevices][n], memory_order_relaxed) != is || !atomic_compare_exchange_strong(&gNew[dev - gDevices][n], &is, 0u)) continue;
            *sampleTime = (Float64)frames;
            *hostTime = time - (UInt64)(gHostTicksPerFrame * M8_BEAT + 0.5);
            break;
        }
        *seed = generation;
        return dev->users && generation == dev->seed ? 0 : kAudioHardwareNotRunningError;
    }
    return kAudioHardwareNotRunningError;
}

static OSStatus WillDoIOOperation(AudioServerPlugInDriverRef d, AudioObjectID o, UInt32 client,
                                  UInt32 op, Boolean *will, Boolean *inPlace) {
    (void)d; (void)client;
    if (!device(o) || !will || !inPlace) return kAudioHardwareBadObjectError;
    *will = o == kSpeakers ? (op == kAudioServerPlugInIOOperationWriteMix) :
                             (op == kAudioServerPlugInIOOperationReadInput);
    *inPlace = true;
    return 0;
}

static OSStatus BeginIOOperation(AudioServerPlugInDriverRef d, AudioObjectID o, UInt32 client,
                                 UInt32 op, UInt32 frames, const AudioServerPlugInIOCycleInfo *info) {
    (void)d; (void)o; (void)client; (void)op; (void)frames; (void)info;
    return 0;
}

static inline int16_t floatToS16(Float32 v) {
    if (!isfinite(v)) return 0;
    v *= 32767.0f;
    if (v >  32767.0f) return  32767;
    if (v < -32768.0f) return -32768;
    return (int16_t)v;
}

static OSStatus copyFrames(Device *dev, bool capture, Float32 *pcm, UInt32 frames) {
    if (!dev->users || !M8_LOAD(&dev->status->running) || M8_LOAD(&dev->status->fault))
        return kAudioHardwareNotRunningError;
    const uint64_t peer = M8_LOAD(&dev->status->cursor);
    const uint64_t queued = capture ? peer - dev->cursor : dev->cursor - peer;
    if ((capture ? peer < dev->cursor : peer > dev->cursor) ||
        queued > M8_CAPACITY || UINT64_MAX - dev->cursor < frames)
        return kAudioHardwareIllegalOperationError;
    uint64_t waiting = queued;
    if (capture) {
        /* Begin only with two periods in hand, and never be far behind what is said now. */
        if (waiting > frames + 6u * M8_PERIOD) {
            dev->cursor = peer - frames - 2u * M8_PERIOD;
            waiting = frames + 2u * M8_PERIOD;
        }
        if (!dev->primed && waiting < frames + 2u * M8_PERIOD) return 0;
        dev->primed = waiting >= frames;
        if (!dev->primed) return 0;
    }
    const uint32_t available = capture ? (uint32_t)waiting : M8_CAPACITY - (uint32_t)waiting;
    const uint32_t count = frames < available ? frames : available;
    const bool rounds = !capture && gParts & M8VoiceRound;
    if (!capture) {
        voicePlay(dev, pcm, count);
        __atomic_store_n(&dev->client->factoryHeld, gHeld, __ATOMIC_RELAXED);
        M8_STORE(&dev->client->factoryFrames, gThrough);
    }
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t slot = (uint32_t)(dev->cursor + i) & (M8_CAPACITY - 1u);
        int16_t *pair = dev->samples + slot * M8_CHANNELS;
        if (capture) {
            pcm[2u*i]     = (Float32)pair[0] / 32768.0f;
            pcm[2u*i + 1] = (Float32)pair[1] / 32768.0f;
        } else if (rounds) {
            pair[0] = voice_round(&gVoice, pcm[2u*i]);
            pair[1] = voice_round(&gVoice, pcm[2u*i + 1]);
        } else {
            pair[0] = floatToS16(pcm[2u*i]);
            pair[1] = floatToS16(pcm[2u*i + 1]);
        }
    }
    if (!dev->users || !M8_LOAD(&dev->status->running) || M8_LOAD(&dev->status->fault)) {
        if (capture) memset(pcm, 0, frames * M8_CHANNELS * sizeof(*pcm));
        return kAudioHardwareNotRunningError;
    }
    if (count < frames)
        __atomic_add_fetch(&dev->client->shortFrames, frames - count, __ATOMIC_RELAXED);
    dev->cursor += count;
    M8_STORE(&dev->client->cursor, dev->cursor);
    return 0;
}

static OSStatus DoIOOperation(AudioServerPlugInDriverRef d, AudioObjectID o, AudioObjectID stream,
                              UInt32 client, UInt32 op, UInt32 frames,
                              const AudioServerPlugInIOCycleInfo *info, void *mainBuf, void *secBuf) {
    (void)d; (void)client; (void)info; (void)secBuf;
    Device *dev = device(o);
    if (!dev || !mainBuf || frames > M8_CAPACITY) return kAudioHardwareIllegalOperationError;
    const bool capture = o == kMicrophones;
    if (stream != (capture ? kInStream : kOutStream) ||
        op != (capture ? kAudioServerPlugInIOOperationReadInput : kAudioServerPlugInIOOperationWriteMix))
        return kAudioHardwareUnsupportedOperationError;
    if (capture) memset(mainBuf, 0, frames * M8_CHANNELS * sizeof(Float32));
    if (atomic_exchange(&dev->copying, true)) return kAudioHardwareIllegalOperationError;
    const OSStatus result = copyFrames(dev, capture, (Float32 *)mainBuf, frames);
    atomic_store(&dev->copying, false);
    return result;
}

static OSStatus EndIOOperation(AudioServerPlugInDriverRef d, AudioObjectID o, UInt32 client,
                               UInt32 op, UInt32 frames, const AudioServerPlugInIOCycleInfo *info) {
    (void)d; (void)o; (void)client; (void)op; (void)frames; (void)info;
    return 0;
}

/* ---- COM vtable & factory ----------------------------------------------- */

static AudioServerPlugInDriverInterface gInterface = {
    NULL,
    QueryInterface,
    AddRef,
    Release,
    Initialize,
    CreateDevice,
    DestroyDevice,
    AddDeviceClient,
    RemoveDeviceClient,
    PerformDeviceConfigurationChange,
    AbortDeviceConfigurationChange,
    HasProperty,
    IsPropertySettable,
    GetPropertyDataSize,
    GetPropertyData,
    SetPropertyData,
    StartIO,
    StopIO,
    GetZeroTimeStamp,
    WillDoIOOperation,
    BeginIOOperation,
    DoIOOperation,
    EndIOOperation
};
static AudioServerPlugInDriverInterface *gInterfacePtr = &gInterface;

static HRESULT QueryInterface(void *self, REFIID uuid, LPVOID *out) {
    if (!out) return E_NOINTERFACE;
    *out = NULL;
    CFUUIDRef requested = CFUUIDCreateFromUUIDBytes(NULL, uuid);
    if (!requested) return E_NOINTERFACE;
    HRESULT r = E_NOINTERFACE;
    if (CFEqual(requested, IUnknownUUID) || CFEqual(requested, kAudioServerPlugInDriverInterfaceUUID)) {
        AddRef(self);
        *out = &gInterfacePtr;
        r = S_OK;
    }
    CFRelease(requested);
    return r;
}

__attribute__((visibility("default")))
void *SurfaceAudio_Create(CFAllocatorRef allocator, CFUUIDRef type) {
    (void)allocator;
    if (!type || !CFEqual(type, kAudioServerPlugInTypeUUID)) return NULL;
    if (pthread_once(&timebaseOnce, initTimebase) || gHostTicksPerFrame <= 0) return NULL;
    return &gInterfacePtr;
}
