/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * 27.3-0.1.9. What SurfaceAudio.cpp in the kernel and the sound plug-in (hal/) agree on. Derived from Guoguang eaa3489,
 * native-audio/X1EAudioAbi.h, adapted from UniXNU-sheng (package/ShengAudioAbi.h, BSD-2-Clause-Patent). Different here: one open per
 * direction, pages of their own for either side, and the beat of the sound itself, by which the system keeps time.
 */
#pragma once
#include <stdint.h>

#define M8_AUDIO_CLASS "SurfaceAudio"
#define M8_AUDIO_CLIENT "SurfaceAudioClient"
#define M8_AUDIO_DIRECTIONS "SurfaceAudioDirections"
#define M8_AUDIO_MAGIC 0x53413830u  /* SA80 */
#define M8_AUDIO_ABI 2u
#define M8_RATE 48000u
#define M8_CHANNELS 2u
#define M8_PERIOD 480u
#define M8_BEAT (30u * M8_PERIOD)   /* frames between two time stamps */
#define M8_CAPACITY 16384u
#define M8_PCM_BYTES (M8_CAPACITY * M8_CHANNELS * sizeof(int16_t))
#define M8_PAGE_BYTES 16384u
enum { M8Playback = 0, M8Capture = 1 };
enum { M8StatusPage = 0, M8ClientPage = 1, M8Samples = 2, M8RegionCount = 3 };
enum { M8Start = 0, M8Stop = 1 };
/* debug.surface_voice: the measured values (equaliser, polarity, trim), the limiter in bands, rounding with dither; and the correction of second harmonics in the speaker block, which is the driver's. MATCH is for a
 * comparison only: the old sound, turned down until it is as loud as the new one; it counts for nothing beside the first two.
 * The speakers as their maker has tuned them (FACTORY, hal/FactorySound.h) work alone: beside them only the rounding may be on. EVEN is for a comparison with them: what else plays is turned down to the loudness of
 * the maker's sound. Nothing is turned up, and no file keeps EVEN. */
enum { M8VoiceBends = 1, M8VoiceBands = 2, M8VoiceRound = 4, M8VoiceSecond = 8, M8VoiceMatch = 16, M8VoiceAll = 31, M8VoiceFactory = 32, M8VoiceEven = 64 };
/* The values that hal/Voice.h works with, in the status page at M8VoiceAt: whole numbers, what they mean and their limits are in SoundVoice.h. */
enum { M8VoiceAt = 1024, M8VoiceSections = 16 };
enum { M8VoiceLowShelf = 1, M8VoicePeak = 2, M8VoiceHighShelf = 3, M8VoiceHighPass = 4 };
typedef struct { int32_t sides, kind, hz10, q1000, db100; } M8VoiceSection;
typedef struct {
    uint32_t turn;             /* odd while the rest is written, and another one after each change: what works and with which values belongs together */
    uint32_t serial;           /* another one for each set of values; 0: there is none */
    uint32_t parts;            /* what works, a mask of the four above */
    int32_t way[2], trim100[2], ceiling1000[3], old100, sections;
    M8VoiceSection section[M8VoiceSections];
} M8VoiceValues;
/* And the maker's, further on in the same page, under the same TURN. What is in the bytes concerns the plug-in alone (FactoryValues). */
enum { M8FactoryAt = 4096, M8FactoryRoom = 1024 };
typedef struct {
    uint32_t serial, bytes;    /* as above, 0: there are none */
    uint32_t crossed, none;    /* 1: the left samples go to the right speaker, and the other way round */
    uint8_t values[M8FactoryRoom];
} M8FactoryValues;

/* Cursors count frames since Start, never bytes. A producer publishes samples
 * before advancing its cursor. The consumer publishes only after copying. */
typedef struct {
    uint32_t magic, version, direction, rate, channels, period, capacity, running;
    uint64_t cursor;           /* kernel consumed (out) or produced (in) */
    uint64_t shortFrames;      /* playback starvation / capture overrun */
    uint64_t invalidCursors;
    int32_t fault;
    uint32_t generation;
    /* The hardware had done BEATFRAMES, a multiple of M8_BEAT, at BEATTIME (mach_absolute_time). BEATTURN is odd while they are written. */
    uint32_t beatTurn, reserved;
    uint64_t beatFrames, beatTime;
} M8AudioStatus;

typedef struct {
    uint64_t cursor;           /* HAL produced (out) or consumed (in) */
    uint64_t shortFrames;      /* playback overrun / capture starvation */
    uint32_t voiceSerial;      /* the values that the plug-in has looked at last, */
    uint32_t voiceWhy;         /* and 0, or why it does not take them (hal/Voice.h); then it sounds as without them */
    uint32_t factorySerial, factoryWhy;     /* the same for the maker's (hal/FactorySound.h) */
    uint64_t factoryFrames;    /* so many have gone through the maker's filters since the plug-in began, */
    uint64_t factoryHeld;      /* and so many of them while his limits or his compressor took something away */
} M8AudioClient;

#define M8_LOAD(p) __atomic_load_n((p), __ATOMIC_ACQUIRE)
#define M8_STORE(p, v) __atomic_store_n((p), (v), __ATOMIC_RELEASE)
#if (M8_CAPACITY & (M8_CAPACITY-1)) != 0
#error Audio ring must have power-of-two capacity
#endif
