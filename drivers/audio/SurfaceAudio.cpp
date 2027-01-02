// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Surface 2076 only, since 27.3-0.1.9. The audio processor's owner: it starts it once, keeps the link to it, and gives the system the speakers
// and the microphones (by the plug-in in hal/), the light sensor (as Apple's own kind of sensor, by Guoguang's X1EAmbientLight.h) and the motion
// sensors (drivers/sensors/MotionDevice.h).
//
// The firmware is the machine owner's, from Microsoft's driver package, and is read from the Data volume (platform/DataFile.h). Without it this
// driver does nothing. It is switched off by surface-sound=0 in the start arguments, and by itself for one start after a start that broke off
// (Trail). One thread does everything here; the clients only leave wishes. At the end of the system the processor is asked to go and then
// stopped: one that is simply stopped takes the machine with it (AdspStart.h).
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOMessage.h>
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/pwr_mgt/RootDomain.h>
#include <libkern/libkern.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>
#include <sys/kauth.h>
#include "../../platform/DataFile.h"
#include "../../platform/DataNote.h"
#include "../../platform/Evidence.h"
#include "../../platform/HardBoard.h"
#include "../../platform/LineWake.h"
#include "../../platform/PaceSwitch.h"
#include "../../platform/Version.h"
#include "../../platform/WakeLine.h"
#include "CacheShare.h"
#include "SoundEngine.h"
#include "SoundVoice.h"
#include "SoundPace.h"
#include "../sensors/LightSensor.h"
#include "../sensors/MotionDevice.h"
#include "../sensors/MotionSensors.h"
#include "../sensors/SensorFiles.h"
#include "../sensors/SensorHost.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/X1EAmbientLight.h"
#include "SoundRing.h"

inline void *operator new(size_t, void *p) noexcept { return p; }
namespace {
using surface8::HardBoard;
// The images of the audio processor beside the rest.
struct Board : HardBoard {
    static constexpr uint32_t workBytes = 256 * 1024;
    uint8_t scratch[workBytes];
    uint8_t *work() { return scratch; }
    surface6::DataFile image[2];
    int read(unsigned i, uint64_t at, void *to, size_t n) const { return image[i].read(at, to, n); }
    uint64_t size(unsigned i) const { return image[i].bytes; }
};
using Dsp = surface8::AdspStart<Board>;
using Link = surface8::AdspLink<Board>;
using Begin = surface8::AdspBegin<Board>;
using Engine = surface8::SoundEngine<Board>;
using Sensors = surface8::SensorHost<Link, Dsp::Stream, Board::Memory>;
using surface8::SoundPace;
constexpr const char *soundNote = "surface-sound-" SURFACE_VERSION ".txt";
constexpr uint32_t places = 1u << Board::Smem | 1u << Board::Mutex | 1u << Board::Ipcc | 1u << Board::Rsc | 1u << Board::CmdDb | 1u << Board::Adsp |
                            1u << Board::AdspDtb | 1u << Board::Smmu | 1u << Board::Lpass | 1u << Board::Tlmm;
// Of the speaker block: what Linux gives this very model (omacom/omarchy-pkgs, 3068), with the amplifiers at their lowest gain and a limiter in
// front. The limiter, which also takes out the lowest tones, is in the sound plug-in (hal/Loudness.h); both have to be there. -12 and -3 of
// 27.3-0.1.12 and 0.1.13, without a limiter, were far too quiet.
constexpr int8_t speakers = 0;
constexpr uid_t soundServer = 202;              // _coreaudiod: nobody else gets at the microphones

// Everything that is too large for a stack, made once.
struct Parts {
    Board board;
    Dsp dsp{board};
    Link talk{dsp};
    uint32_t words[16384];
    surface8::SensorFiles files;
    surface8::SoundPace pace;
    surface6::LineWake<surface6::WakeLine<32 + 229>> wake;
    surface8::Doorbell<Board> bell{board, surface8::AdspNumbers::doorbell, {Link::dataSignal, Dsp::stateSignal}};
    bool taken;                     // the line: the kernel's part gives it once
    bool listens() const { return pace.line == surface6::LineOn && wake.trust.phase != surface6::LineTrust::Over; }
    // By the thread, whenever it is about to rest: what the switch wants.
    void turn()
    {
        const bool wants = __atomic_load_n(&pace.level, __ATOMIC_ACQUIRE) == 2;
        if (wants == (pace.line != surface6::LineUntried)) return;
        if (!wants) return stop();
        if (!taken) taken = wake.io.take([](void *w) { static_cast<decltype(&wake)>(w)->ring(); }, &wake);
        if (taken) { bell.open(true); wake.trust = {}; wake.empty = 0; wake.begin(Board::now() / 1000); }
        __atomic_store_n(&pace.line, uint32_t(taken ? surface6::LineOn : surface6::LineRefused), __ATOMIC_RELEASE);
    }
    void stop()
    {
        if (pace.line == surface6::LineOn) { wake.end(); bell.open(false); }
        __atomic_store_n(&pace.line, uint32_t(surface6::LineUntried), __ATOMIC_RELEASE);
    }
};
Parts *paced;
// sysctl debug.surface_audio_pace (PaceSwitch.h): 2 with the doorbell's interrupt while sound runs.
int audioPace(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    auto *p = __atomic_load_n(&paced, __ATOMIC_ACQUIRE);
    if (!p) return ENXIO;
    static surface6::PaceSwitch<surface6::PaceOs> keeper{{"surface-soundline-" SURFACE_VERSION ".txt"}};
    return surface6::servePace(req, keeper, p->pace.level, p->pace.line, 2, [p](char *to, size_t room) {
        const auto get = [](const uint32_t &v) { return unsigned(__atomic_load_n(&v, __ATOMIC_RELAXED)); };
        return snprintf(to, room, "looks=%u rests=%u phase=%u rang=%u rounds=%u empty=%u missed=%u strange=%u,%x code=%x", get(p->pace.looks), get(p->pace.rests), p->wake.trust.phase,
                        get(p->wake.rang), p->wake.rounds, p->wake.empty, p->wake.trust.missed, get(p->bell.strange), get(p->bell.stranger), p->wake.io.code);
    });
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_audio_pace, CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, audioPace, "A", "Surface: how often the audio processor's thread looks (0, 1, 2)");
// The speakers' sound (SoundVoice.h, hal/Voice.h). What is to be comes from /private/var/db/surface-2076/voice.txt at the start, if it is there, and from root at any time; without it, and with
// debug.surface_voice at 0, it sounds as before 27.3-1.2.0. The plug-in has it within 10 ms, the chip its part within 0.2 s.
//   sudo sysctl debug.surface_voice=0                  the old sound; any other mask: which parts work (M8VoiceBends and so on, AudioAbi.h)
//   sudo sysctl debug.surface_voice_values="1 7 ..."   values and mask at once; a line that is not right changes nothing
//   sysctl -n debug.surface_voice_values               what there is, and what the plug-in says of it: taken=SERIAL why=0
// And the speakers as their maker has tuned them (hal/FactorySound.h), from factory.dat in the same folder or from root, in hexadecimal digits. Having the values switches nothing on,
// and every start begins with the original sound: who wants the maker's asks again (the control center does).
//   sysctl debug.surface_sound_factory=1               the maker's sound (the same as 36 below), 0 the original one; for everybody. Read: v=1 on=N there=N why=N
//   sudo sysctl debug.surface_voice=32                 the maker's sound; with anything but 4 beside it: refused. 64 beside the others: for a comparison, no louder than the maker's
//   sudo sysctl debug.surface_voice_factory="5346..."  the values; read, it says nothing of what is in them. frames=: so many have gone through the maker's filters, held=: and so many while his limits took something away
struct VoiceDesk {
    IOLock *lock = nullptr;                     // of SET and FILE; never held while memory of a program is touched
    surface8::SoundVoice set;
    surface8::SoundFactory maker;
    uint32_t version = 1;                       // another one after each change of SET, its parts or its values
    uint64_t answer = 0, makerAnswer = 0;       // the plug-in's: the number of the values that it has looked at, and below it why it refused them
    unsigned refused = 0;                       // the number that was not right in the last line
    bool file = false, makerFile = false;       // the values are those of the file
    bool makerRefused = false;
    uint64_t makerFrames = 0, makerHeld = 0;    // the plug-in's counters
    uint32_t second = 0;                        // the chip corrects second harmonics
    template<class Change> void with(Change change)
    {
        IOLockLock(lock);
        if (change()) __atomic_store_n(&version, version + 1 ? version + 1 : 1, __ATOMIC_RELEASE);
        IOLockUnlock(lock);
    }
    unsigned take(const char *line, bool from)
    {
        unsigned no = 0;
        with([&] { if (!(no = refused = set.take(line))) file = from; return !no; });
        return no;
    }
    bool takeMaker(const uint8_t *from, uint32_t bytes, bool ofFile)
    {
        bool good = false;
        with([&] { if ((good = maker.take(from, bytes))) makerFile = ofFile; makerRefused = !good; return good; });
        return good;
    }
    void start()
    {
        uint32_t bytes = 0;
        if (uint8_t *line = surface6::DataFile::whole("voice.txt", surface8::SoundVoice::room, bytes)) { (void)take(reinterpret_cast<const char *>(line), true); IOFree(line, bytes + 1); }
        if (uint8_t *all = surface6::DataFile::whole("factory.dat", M8FactoryRoom, bytes)) { (void)takeMaker(all, bytes, true); IOFree(all, bytes + 1); }
    }
    // By the sound's thread. Values count as a whole: as long as the plug-in has not taken them, or if it refuses them, the chip corrects nothing either.
    bool seconds()
    {
        const uint64_t said = __atomic_load_n(&answer, __ATOMIC_RELAXED);
        IOLockLock(lock);
        const bool is = set.parts & M8VoiceSecond && (!set.values.serial || said == uint64_t(set.values.serial) << 32);
        IOLockUnlock(lock);
        return is;
    }
    void tell(surface8::SoundRing &r, bool crossed)
    {
        if (r.values && (r.told != __atomic_load_n(&version, __ATOMIC_ACQUIRE) || r.over != crossed)) { IOLockLock(lock); r.voice(version, set.parts, set.values, crossed, maker); IOLockUnlock(lock); }
        if (!r.client) return;
        hear(r.client->voiceSerial, r.client->voiceWhy, answer);
        hear(r.client->factorySerial, r.client->factoryWhy, makerAnswer);
        __atomic_store_n(&makerFrames, __atomic_load_n(&r.client->factoryFrames, __ATOMIC_RELAXED), __ATOMIC_RELAXED);
        __atomic_store_n(&makerHeld, __atomic_load_n(&r.client->factoryHeld, __ATOMIC_RELAXED), __ATOMIC_RELAXED);
    }
    static void hear(const uint32_t &from, const uint32_t &reason, uint64_t &to)
    {
        const uint32_t serial = M8_LOAD(&from), why = __atomic_load_n(&reason, __ATOMIC_ACQUIRE);
        if (serial == __atomic_load_n(&from, __ATOMIC_RELAXED)) __atomic_store_n(&to, uint64_t(serial) << 32 | why, __ATOMIC_RELAXED);
    }
} speech;
int voiceParts(struct sysctl_oid *oid, void *, int, struct sysctl_req *req)
{
    int v = 0;
    speech.with([&] { v = int(speech.set.parts); return false; });
    const int err = sysctl_handle_int(oid, &v, 0, req);
    if (err || !req->newptr) return err;
    if (v < 0 || !surface8::SoundVoice::together(uint32_t(v))) return EINVAL;
    speech.with([&] { const bool other = speech.set.parts != uint32_t(v); speech.set.parts = uint32_t(v); return other; });
    return 0;
}
int voiceValues(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    constexpr unsigned room = surface8::SoundVoice::room + 128;
    char *line = static_cast<char *>(IOMallocZero(room));
    if (!line) return ENOMEM;
    int err = 0;
    if (req->newptr) {
        if (!req->newlen || req->newlen >= surface8::SoundVoice::room) err = EINVAL;
        else if (!(err = SYSCTL_IN(req, line, req->newlen)) && speech.take(line, false)) err = EINVAL;
        bzero(line, room);
    }
    speech.with([&] {
        const uint64_t said = __atomic_load_n(&speech.answer, __ATOMIC_RELAXED);
        const int n = snprintf(line, room, "v=1 serial=%u taken=%u why=%u refused=%u file=%u second=%u set=", speech.set.values.serial, unsigned(said >> 32), unsigned(said), speech.refused, unsigned(speech.file),
                               unsigned(__atomic_load_n(&speech.second, __ATOMIC_RELAXED)));
        if (speech.set.values.serial) (void)speech.set.line(line + n, room - unsigned(n), snprintf);
        return false;
    });
    if (!err) err = SYSCTL_OUT(req, line, strnlen(line, room - 1) + 1);
    IOFree(line, room);
    return err;
}
int voiceFactory(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    constexpr unsigned room = 2 * M8FactoryRoom + 2;
    if (req->newptr) {
        if (!req->newlen || req->newlen >= room) return EINVAL;
        char *text = static_cast<char *>(IOMallocZero(room));
        if (!text) return ENOMEM;
        int err = SYSCTL_IN(req, text, req->newlen);
        if (!err) { const uint32_t bytes = surface8::SoundFactory::digits(text); if (!speech.takeMaker(reinterpret_cast<const uint8_t *>(text), bytes, false)) err = EINVAL; }
        IOFree(text, room);
        if (err) return err;
    }
    char line[224] = {};
    speech.with([&] {
        const uint64_t said = __atomic_load_n(&speech.makerAnswer, __ATOMIC_RELAXED);
        snprintf(line, sizeof(line), "v=1 serial=%u taken=%u why=%u refused=%u file=%u bytes=%u sum=%08x frames=%llu held=%llu", speech.maker.serial, unsigned(said >> 32), unsigned(said), unsigned(speech.makerRefused), unsigned(speech.makerFile), speech.maker.bytes, speech.maker.sum(),
                 (unsigned long long)__atomic_load_n(&speech.makerFrames, __ATOMIC_RELAXED), (unsigned long long)__atomic_load_n(&speech.makerHeld, __ATOMIC_RELAXED));
        return false;
    });
    return SYSCTL_OUT(req, line, strnlen(line, sizeof(line) - 1) + 1);
}
int soundFactory(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    using surface8::SoundWord;
    char text[SoundWord::room] = {}, word[3] = {};
    speech.with([&] { (void)SoundWord::print(text, snprintf, speech.set.parts, speech.maker, __atomic_load_n(&speech.makerAnswer, __ATOMIC_RELAXED)); return false; });
    int err = SYSCTL_OUT(req, text, strnlen(text, sizeof(text) - 1) + 1);
    if (err || !req->newptr) return err;
    if (!req->newlen || req->newlen >= sizeof(word)) return EINVAL;
    if ((err = SYSCTL_IN(req, word, req->newlen))) return err;
    speech.with([&] { bool other; err = SoundWord::take(word, unsigned(req->newlen), speech.maker, speech.set.parts, other); return other; });
    return err;
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_sound_factory, CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED, nullptr, 0, soundFactory, "A", "Surface: 1 the speakers as their maker has tuned them, 0 the original sound");
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_voice, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, voiceParts, "I", "Surface: 1 measured values, 2 limiter in bands, 4 rounding with dither, 8 second harmonics; 16 the old sound as loud as the new; or 32 the maker's sound; 0 the old sound");
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_voice_values, CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, voiceValues, "A", "Surface: the values of the speakers' sound (SoundVoice.h)");
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_voice_factory, CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, voiceFactory, "A", "Surface: the maker's values for the speakers, of this machine's own Windows");
template<class T, class... A> T *make(A &&...a) { void *p = IOMallocZero(sizeof(T)); return p ? new (p) T{static_cast<A &&>(a)...} : nullptr; }
} // namespace

class SurfaceAudio : public IOService {
    OSDeclareDefaultStructors(SurfaceAudio)
public:
    bool start(IOService *provider) override;
    IOReturn newUserClient(task_t task, void *token, UInt32 type, OSDictionary *properties, IOUserClient **out) override;
    void run();
    // The clients' wishes. TAKES: a direction to a client's ring, or away from it. Returns when it is so.
    IOReturn want(unsigned side, surface8::SoundRing *ring);
    bool ready;
private:
    int begin();
    void sensors();
    void loop();
    void change(unsigned side);
    void report(uint64_t now);
    void finish();
    static IOReturn ending(void *self, void *, UInt32 message, IOService *, void *, vm_size_t);
    static bool pull(void *self, int16_t *to);
    static void push(void *self, const int16_t *from, unsigned frames);
    static void beat(void *self, unsigned side, uint64_t periods, uint64_t now);
    static void light(void *self, surface8::SensorStream &);
    static void motion(void *self, surface8::MotionReport::Kind, const surface8::SensorStream &);
    static void held(void *self, int edge);
    void moves(uint64_t now);
    static void mark(void *self, const char *what);
    Parts *p;
    Dsp::Stream *own, *sensorWay;
    Engine *engine;
    Sensors *host;
    surface8::SensorDesk *desk;
    surface8::LightSensor *eye;
    surface8::MotionSensors *ear;       // of the balance
    SurfaceMotionDevice *body;
    X1EAmbientLightDevice *lamp;
    IOLock *lock;
    surface8::SoundRing *rings[2], *wishes[2];
    bool asked[2], closing, closed, broken;
    int answers[2], why;
    uint64_t ticks, asking;
    unsigned starts[2], faults, tries;
    bool tested, upsideDown;            // the motion sensors were all tried once; the picture stands on its head
    surface8::LightSensor::Reading last;
};
OSDefineMetaClassAndStructors(SurfaceAudio, IOService)

// One direction for the sound plug-in: three pieces of memory and two calls.
class SurfaceAudioClient : public IOUserClient {
    OSDeclareDefaultStructors(SurfaceAudioClient)
public:
    bool initWithTask(task_t owner, void *token, UInt32 type, OSDictionary *properties) override
    {
        side = type;
        return type < 2 && IOUserClient::initWithTask(owner, token, type, properties);
    }
    bool start(IOService *provider) override
    {
        if (!(driver = OSDynamicCast(SurfaceAudio, provider)) || !IOUserClient::start(provider)) return false;
        for (unsigned i = 0; i < M8RegionCount; ++i) {
            pages[i] = IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task, IOOptionBits(kIODirectionInOut) | IOOptionBits(kIOMemoryKernelUserShared),
                                                                   i == M8Samples ? M8_PCM_BYTES : M8_PAGE_BYTES, PAGE_SIZE);
            if (!pages[i]) return false;
            bzero(pages[i]->getBytesNoCopy(), pages[i]->getLength());
        }
        ring.status = static_cast<M8AudioStatus *>(pages[M8StatusPage]->getBytesNoCopy());
        ring.client = static_cast<const M8AudioClient *>(pages[M8ClientPage]->getBytesNoCopy());
        ring.samples = static_cast<int16_t *>(pages[M8Samples]->getBytesNoCopy());
        if (side == M8Playback) {
            auto *page = static_cast<uint8_t *>(pages[M8StatusPage]->getBytesNoCopy());
            ring.values = reinterpret_cast<M8VoiceValues *>(page + M8VoiceAt);
            ring.factory = reinterpret_cast<M8FactoryValues *>(page + M8FactoryAt);
            static_assert(M8VoiceAt + sizeof(M8VoiceValues) <= M8FactoryAt && M8FactoryAt + sizeof(M8FactoryValues) <= M8_PAGE_BYTES);
        }
        ring.status->magic = M8_AUDIO_MAGIC; ring.status->version = M8_AUDIO_ABI; ring.status->direction = side; ring.status->rate = M8_RATE;
        ring.status->channels = M8_CHANNELS; ring.status->period = M8_PERIOD; ring.status->capacity = M8_CAPACITY;
        return true;
    }
    void leave() { if (on && driver) (void)driver->want(side, nullptr); on = false; }
    void stop(IOService *provider) override { leave(); IOUserClient::stop(provider); }
    IOReturn clientClose() override { leave(); if (!isInactive()) terminate(); return kIOReturnSuccess; }
    void free() override { for (auto *&m : pages) OSSafeReleaseNULL(m); IOUserClient::free(); }
    IOReturn clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory) override
    {
        if (type >= M8RegionCount || !pages[type]) return kIOReturnBadArgument;
        *options = type == M8StatusPage || (type == M8Samples && side == M8Capture) ? kIOMapReadOnly : 0;
        pages[type]->retain();
        *memory = pages[type];
        return kIOReturnSuccess;
    }
    IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *a, IOExternalMethodDispatch *, OSObject *, void *) override
    {
        if (a->scalarInputCount || a->structureInputSize || a->scalarOutputCount || a->structureOutputSize) return kIOReturnBadArgument;
        if (selector == M8Stop) { leave(); return kIOReturnSuccess; }
        if (selector != M8Start || on) return kIOReturnBadArgument;
        on = true;
        const IOReturn rc = driver->want(side, &ring);
        if (rc) on = false;
        return rc;
    }
private:
    SurfaceAudio *driver;
    IOBufferMemoryDescriptor *pages[M8RegionCount];
    surface8::SoundRing ring{};
    unsigned side;
    bool on;
};
OSDefineMetaClassAndStructors(SurfaceAudioClient, IOUserClient)

bool SurfaceAudio::start(IOService *provider)
{
    unsigned v = 1;
    if ((PE_parse_boot_argn("surface-sound", &v, sizeof(v)) && !v) || !IOService::start(provider)) return false;
    return (lock = IOLockAlloc()) && surface6::launch<SurfaceAudio, &SurfaceAudio::run>(this);
}

IOReturn SurfaceAudio::newUserClient(task_t task, void *token, UInt32 type, OSDictionary *properties, IOUserClient **out)
{
    const uid_t who = kauth_cred_getuid(kauth_cred_get());
    if (!ready || (who != soundServer && who)) return kIOReturnNotPermitted;
    auto *c = OSTypeAlloc(SurfaceAudioClient);
    if (!c || !c->initWithTask(task, token, type, properties)) { OSSafeReleaseNULL(c); return kIOReturnBadArgument; }
    if (!c->attach(this)) { c->release(); return kIOReturnError; }
    if (!c->start(this)) { c->detach(this); c->release(); return kIOReturnNoMemory; }
    *out = c;
    return kIOReturnSuccess;
}

IOReturn SurfaceAudio::want(unsigned side, surface8::SoundRing *ring)
{
    IOLockLock(lock);
    while (asked[side]) IOLockSleep(lock, &answers[side], THREAD_UNINT);
    if (broken || closing) {
        // The thread is about to let go of every ring; only then may a client go.
        while (!ring && rings[side]) { IOLockUnlock(lock); IOSleep(5); IOLockLock(lock); }
        IOLockUnlock(lock);
        return ring ? kIOReturnNotReady : kIOReturnSuccess;
    }
    if (ring && rings[side]) { IOLockUnlock(lock); return kIOReturnExclusiveAccess; }
    wishes[side] = ring;
    asked[side] = true;
    IOLockWakeup(lock, &asked, true);
    p->wake.kick();
    // Until the thread has done it: the ring must not go before it has let go of it.
    while (asked[side]) IOLockSleep(lock, &answers[side], THREAD_UNINT);
    const int rc = answers[side];
    IOLockUnlock(lock);
    return rc ? kIOReturnIOError : kIOReturnSuccess;
}

// With the picture on its head the left speaker is the right one. Turned by a quarter they are above each other, and stay as they are.
bool SurfaceAudio::pull(void *self, int16_t *to)
{
    auto &a = *static_cast<SurfaceAudio *>(self);
    auto *r = a.rings[M8Playback];
    if (r) speech.tell(*r, a.upsideDown);
    if (!r || !r->pull(to)) return false;
    if (a.upsideDown) Engine::swap(to);
    return true;
}
void SurfaceAudio::push(void *self, const int16_t *from, unsigned frames) { if (auto *r = static_cast<SurfaceAudio *>(self)->rings[M8Capture]) r->push(from, frames); }
void SurfaceAudio::beat(void *self, unsigned side, uint64_t periods, uint64_t now)
{
    uint64_t at;
    nanoseconds_to_absolutetime(now * 1000, &at);
    if (auto *r = static_cast<SurfaceAudio *>(self)->rings[side]) r->beat(periods, at);
}
void SurfaceAudio::mark(void *, const char *what) { surface8::Trail{soundNote}.step(what); }

void SurfaceAudio::light(void *self, surface8::SensorStream &s)
{
    auto &a = *static_cast<SurfaceAudio *>(self);
    const auto r = a.last = surface8::LightSensor::work(s);
    if (!a.lamp) {
        auto *d = OSTypeAlloc(X1EAmbientLightDevice);
        if (d && d->initAls() && d->attach(&a)) {
            if (d->start(&a)) { d->registerService(); a.lamp = d; } else d->detach(&a);
        }
        if (!a.lamp) { OSSafeReleaseNULL(d); a.eye->take = nullptr; return; }
    }
    (void)a.lamp->deliverSample(r.centilux, uint16_t(r.kelvin), uint16_t(r.x), uint16_t(r.y), 1);
}

// A reading, while a program wants them.
void SurfaceAudio::motion(void *self, surface8::MotionReport::Kind kind, const surface8::SensorStream &s)
{
    using Report = surface8::MotionReport;
    if (auto *d = static_cast<SurfaceAudio *>(self)->body) (void)d->show(kind == Report::Orient ? Report::held(s.raw[0]) : Report::of(kind, s.raw));
}

// Another edge of the panel is up.
void SurfaceAudio::held(void *self, int edge) { if (auto *d = static_cast<SurfaceAudio *>(self)->body) d->say("SurfaceEdge", unsigned(edge)); }

// The motion sensors, on every turn of the loop.
void SurfaceAudio::moves(uint64_t now)
{
    using Report = surface8::MotionReport;
    if (!body) {
        // As soon as the accelerometer speaks: without it there is nothing to see.
        if (ear->way[Report::Accel].s.readings) {
            auto *d = OSTypeAlloc(SurfaceMotionDevice);
            if (d && d->init(nullptr) && d->attach(this)) {
                if (d->start(this)) { d->registerService(); body = d; } else d->detach(this);
            }
            if (!body) { OSSafeReleaseNULL(d); ear = nullptr; return; }
            if (ear->posture.edge >= 0) held(this, ear->posture.edge);
        }
    } else ear->wanted = body->wanted();
    ear->look(now);
    if (tested) return;
    for (const auto &w : ear->way) if (!w.tested) return;
    tested = true;
    // What each of them gave, as it said it: thousandths of m/s², rad/s, µT, m/s², and how the machine is held. Zeros and "none" are readings that did not come.
    auto say = [&](const char *name, unsigned i) {
        const auto &w = ear->way[i];
        auto v = [&](unsigned k) { return int(Report::millionths(w.first[k]) / 1000); };
        p->board.say("motion %s=%s at=%d,%d,%d raw=%x trust=%u rate=%x readings=%u refused=%u errors=%u asked=%u last=%u\n", name, w.tried ? "good" : w.s.known ? "silent" : "none",
                     v(0), v(1), v(2), w.first[0], w.s.trust, w.s.rate, w.s.readings, w.s.refused, w.s.errors, w.s.tries, w.s.last);
    };
    say("accel", Report::Accel); say("gyro", Report::Gyro); say("mag", Report::Mag); say("gravity", Report::Gravity); say("orient", Report::Orient);
    p->board.say("motion edge=%d\n", ear->posture.edge);
}

int SurfaceAudio::begin()
{
    auto &b = p->board;
    if (!b.open(places, 3u << 20)) return -1;
    b.talks = true;
    if (!surface8::Trail::wait()) return -2;
    if (b.image[0].open("adsp_dtbs.elf") || b.image[1].open("qcadsp8480.mbn")) return -3;
    if (!surface8::Trail{soundNote}.may()) return -4;
    mark(this, "cach");
    surface8::CacheShare cache;
    const bool shared = cache.run(b.platform);
    b.say("cache good=%d before=%x,%x,%x after=%x,%x,%x why=%u,%u,%u\n", shared, cache.before[0], cache.before[1], cache.before[2],
          cache.after[0], cache.after[1], cache.after[2], cache.why[0], cache.why[1], cache.why[2]);
    if (!shared) return -7;             // it would end itself sooner or later
    const auto tables = b.memory(Dsp::tablePages * 4096);
    own = make<Dsp::Stream>(p->dsp.registers, reinterpret_cast<volatile uint64_t *>(tables.data), tables.at, Dsp::tablePages);
    if (!tables.data || !own) return -5;
    const int rc = Begin::run(p->dsp, p->talk, *own, p->words, mark, this);
    for (auto &f : b.image) f.close();
    if (rc) {
        char text[120];
        p->dsp.reason(text, sizeof(text));
        b.say("sound stopped=%s\n", text);
        // One that has not begun to talk can be stopped at once.
        if (!p->dsp.running) p->dsp.stop();
        return rc;
    }
    const auto memory = b.memory(Engine::need);
    const Engine::Ports ports{this, pull, push, beat};
    engine = memory.data ? make<Engine>(p->dsp, p->talk, memory, ports, speakers) : nullptr;
    return engine ? 0 : -6;
}

void SurfaceAudio::sensors()
{
    auto &b = p->board;
    uint32_t bytes = 0;
    uint8_t *pack = surface6::DataFile::whole("sensors.pack", 2u << 20, bytes);     // stays: the files are read in place
    if (!pack) return;
    p->files.grow = [](void *old, uint32_t had, uint32_t n) -> void * { if (old) IOFree(old, had); return n ? IOMallocZero(n) : nullptr; };
    if (!p->files.load(pack, bytes)) { IOFree(pack, bytes + 1); return; }
    const auto tables = b.memory(8 * 4096), memory = b.memory(256 * 1024);
    if (!tables.data || !memory.data) return;
    sensorWay = make<Dsp::Stream>(p->dsp.registers, reinterpret_cast<volatile uint64_t *>(tables.data), tables.at, 8u);
    host = make<Sensors>(p->talk, p->files.ops, memory);
    desk = make<surface8::SensorDesk>();
    eye = make<surface8::LightSensor>(p->talk.router);
    ear = make<surface8::MotionSensors>(p->talk.router);
    if (!sensorWay || !host || !desk || !eye || !ear) return;
    int rc = int(sensorWay->map(Sensors::at, memory.at, memory.bytes, Dsp::Stream::Plain));
    b.alone(true);
    if (!rc && !(rc = int(sensorWay->open())) && !(rc = int(sensorWay->route(0x1003, 0x80)))) rc = int(sensorWay->route(0x1063, 0x20));
    b.alone(false);
    mark(this, "sens");
    eye->context = ear->context = this;
    eye->take = light;
    ear->give = motion;
    ear->turned = held;
    desk->add(*eye);
    ear->open(*desk);
    desk->open(p->talk.router);
    if (rc) b.say("sensors way=%d\n", rc); else tries = 30;
}

// A wish of a client, on this thread.
void SurfaceAudio::change(unsigned side)
{
    auto *ring = wishes[side];
    int rc = 0;
    if (ring) {
        uint64_t length, last;
        nanoseconds_to_absolutetime(uint64_t(M8_BEAT) * 1000000000 / M8_RATE, &length);
        ++starts[side];
        if (side == M8Playback) engine->codec.second = speech.seconds();
        rc = engine->on(Engine::Side(side));
        // Until the amplifiers are on: from then on what the system gives is heard, and none of it waits longer than it has to.
        for (unsigned i = 0; !rc && side == M8Playback && !engine->output && i < 300; ++i) { rc = engine->step(); IOSleep(1); }
        // Its beat goes on from the last piece that came back, not from now: until 27.3-1.1.24 the first beat of the speakers came 60 ms too early.
        if (!rc) { const auto &p = engine->paths[side]; nanoseconds_to_absolutetime(p.last * 1000, &last); ring->begin(side, last, length, p.done - (p.in - p.out)); if (side == M8Playback) speech.tell(*ring, upsideDown); rings[side] = ring; }
        else (void)engine->off(Engine::Side(side));
    } else {
        if (rings[side]) rings[side]->end(0);
        rings[side] = nullptr;
        (void)engine->off(Engine::Side(side));      // what it cannot do cleanly it does by the amplifiers' pin
    }
    if (rc) { ++faults; p->board.say("sound side=%u on=%d status=%x at=%llx\n", side, rc, p->talk.status, engine->codec.diagnostics().failingAddress); }
    IOLockLock(lock);
    answers[side] = rc;
    asked[side] = false;
    IOLockWakeup(lock, &answers[side], false);
    IOLockUnlock(lock);
}

void SurfaceAudio::report(uint64_t now)
{
    const auto &d = engine->codec.diagnostics();
    p->board.say("sound up=%u starts=%u,%u faults=%u bad=%llu,%llu empty=%llu bus=%x errors=%x,%x odd=%u light=%u.%02u kelvin=%u readings=%u refused=%u questions=%u writes=%u "
                 "outside=%u why=%d\n", unsigned(now / 1000000), starts[0], starts[1], faults, engine->paths[0].bad, engine->paths[1].bad, engine->paths[0].empty, d.busFaults,
                 d.paError[0], d.paError[1], p->talk.odd, last.centilux / 100, last.centilux % 100, last.kelvin, eye ? eye->readings : 0, eye ? eye->refused : 0,
                 host ? host->asked : 0, p->files.written, p->board.outside, why);
    if (ear) p->board.say("motion edge=%d reads=%u readings=%u,%u,%u,%u,%u errors=%u,%u,%u,%u,%u code=%u,%u,%u,%u,%u from=%u,%u,%u,%u,%u\n", ear->posture.edge, ear->wanted, ear->way[0].s.readings, ear->way[1].s.readings,
                          ear->way[2].s.readings, ear->way[3].s.readings, ear->way[4].s.readings, ear->way[0].s.errors, ear->way[1].s.errors, ear->way[2].s.errors,
                          ear->way[3].s.errors, ear->way[4].s.errors, ear->way[0].s.code, ear->way[1].s.code, ear->way[2].s.code, ear->way[3].s.code, ear->way[4].s.code,
                          ear->way[0].s.from, ear->way[1].s.from, ear->way[2].s.from, ear->way[3].s.from, ear->way[4].s.from);
}

void SurfaceAudio::loop()
{
    const uint64_t begun = Board::now();
    uint64_t next = begun + 60000000, looked = 0;
    uint32_t files = 0;
    bool noted = false;         // no note at the end of the system: the disk may be gone by then
    while (!closing && !broken) {
        int rc = engine->step();
        const uint64_t now = Board::now();
        if (!rc && host && host->listening && host->step()) { p->board.say("sensors ended=%d\n", host->why); host->listening = false; }
        // The sensors' part of the processor needs a moment after the start before it can be asked, and nothing is asked while sound runs.
        if (!rc && tries && now > asking && !engine->busy()) {
            const int answer = host->open();
            --tries;
            asking = Board::now() + 1000000;
            if (host->listening || !tries) { p->board.say("sensors files=%u open=%d result=%x left=%u\n", p->files.count, answer, unsigned(host->result), tries); tries = 0; asking = 0; }
        }
        // The sensors need some seconds to find each other.
        if (eye && host && host->listening && !eye->readings && now > asking) { asking = now + 5000000; eye->ask(); }
        if (ear && host && host->listening && (eye->readings || eye->tries > 6)) moves(now);
        if (now - looked > 200000) {
            looked = now;
            // Should the chip not let go of it, or have taken it on one side only: off, again and again. Should it not take it: once.
            if (const bool second = speech.seconds(); !rc && (engine->codec.torn || second != engine->codec.second)) (void)engine->codec.correct(second && !engine->codec.torn);
            __atomic_store_n(&speech.second, uint32_t(engine->codec.corrects), __ATOMIC_RELAXED);
            upsideDown = surface6::numberResource("SurfaceRotation") == 180;
            if (p->dsp.look() & Dsp::Fatal) {
                char text[120];
                p->dsp.reason(text, sizeof(text));
                p->board.say("sound processor=%s\n", text);
                broken = true;
            }
        }
        if (rc && !broken) {
            // A side that fails is switched off and says so to its client; without the link nothing is left to do.
            ++faults;
            why = rc;
            const auto &d = engine->codec.diagnostics();
            p->board.say("sound fault=%d first=%d at=%llx errors=%x,%x\n", rc, d.firstError, d.failingAddress, d.paError[0], d.paError[1]);
            for (unsigned s = 0; s < 2; ++s) {
                if (rings[s]) rings[s]->end(rc);
                (void)engine->off(Engine::Side(s));
            }
            if (rc == Link::Broken) broken = true;
        }
        if (!noted && now - begun > 8000000) { noted = true; surface8::Trail{soundNote}.good(); }
        if (now > next) { report(now); next = now + (now < 300000000 ? 60000000 : 600000000); }
        // The sensors want something: a file, an answer, or a program wants the readings.
        const bool stirs = tries || (host && host->listening && ((eye && !eye->readings) || host->asked != files || (ear && (ear->asking >= 0 || ear->wanted || !tested))));
        if (host) files = host->asked;
        const unsigned ms = p->pace.rest(engine->busy() || now - begun < 20000000, stirs, unsigned(now / 1000));
        p->turn();
        const bool line = engine->busy() && p->listens();
        if (line) {
            __atomic_store_n(&p->pace.rests, p->pace.rests + 1, __ATOMIC_RELAXED);
            p->wake.rest(now / 1000, p->wake.trust.relies() ? SoundPace::lineMs : ms, true, false, [this] { const bool rang = p->bell.take(); return p->talk.brought() || rang; });
        }
        IOLockLock(lock);
        if (!asked[0] && !asked[1] && !closing && !line) {
            uint64_t due;
            clock_interval_to_deadline(ms, kMillisecondScale, &due);
            (void)IOLockSleepDeadline(lock, &asked, due, THREAD_UNINT);
        }
        const bool wished[2] = {asked[0], asked[1]};
        IOLockUnlock(lock);
        for (unsigned s = 0; s < 2; ++s) if (wished[s]) change(s);
    }
}

// Nobody waits for this thread any more afterwards.
void SurfaceAudio::finish()
{
    __atomic_store_n(&paced, static_cast<Parts *>(nullptr), __ATOMIC_RELEASE);
    p->stop();
    IOLockLock(lock);
    broken = true;
    for (unsigned s = 0; s < 2; ++s) {
        if (rings[s]) rings[s]->end(-1);
        rings[s] = nullptr;
        if (asked[s]) { answers[s] = -1; asked[s] = false; IOLockWakeup(lock, &answers[s], false); }
    }
    IOLockUnlock(lock);
    if (engine) engine->end();
    if (p->dsp.running && (p->dsp.look() & Dsp::Fatal || p->talk.leave())) {
        p->dsp.stop();
        if (sensorWay) { p->board.alone(true); sensorWay->close(); p->board.alone(false); }
        p->dsp.running = false;
    }
}

IOReturn SurfaceAudio::ending(void *self, void *, UInt32 message, IOService *, void *, vm_size_t)
{
    if (message != kIOMessageSystemWillPowerOff && message != kIOMessageSystemWillRestart) return kIOReturnSuccess;
    auto *d = static_cast<SurfaceAudio *>(self);
    IOLockLock(d->lock);
    d->closing = true;
    IOLockWakeup(d->lock, &d->asked, true);
    IOLockUnlock(d->lock);
    d->p->wake.kick();
    for (unsigned i = 0; i < 6000 && !__atomic_load_n(&d->closed, __ATOMIC_ACQUIRE); ++i) IOSleep(1);
    return kIOReturnSuccess;
}

void SurfaceAudio::run()
{
    if (!(p = make<Parts>())) return;
    const uint64_t from = Board::now();
    why = begin();
    p->board.say("sound ready=%d state=%x ms=%u memory=%u\n", why, p->talk.state, unsigned((Board::now() - from) / 1000), p->board.used);
    if (why) return;
    if (getPMRootDomain()) (void)registerPrioritySleepWakeInterest(&SurfaceAudio::ending, this, nullptr);
    sensors();
    if (!(speech.lock = IOLockAlloc())) return;
    speech.start();
    ready = true;
    setProperty(M8_AUDIO_DIRECTIONS, 3ULL, 32);
    __atomic_store_n(&paced, p, __ATOMIC_RELEASE);
    sysctl_register_oid(&sysctl__debug_surface_audio_pace);
    sysctl_register_oid(&sysctl__debug_surface_voice);
    sysctl_register_oid(&sysctl__debug_surface_voice_values);
    sysctl_register_oid(&sysctl__debug_surface_voice_factory);
    sysctl_register_oid(&sysctl__debug_surface_sound_factory);
    registerService();
    loop();
    finish();
    __atomic_store_n(&closed, true, __ATOMIC_RELEASE);
}

extern "C" kern_return_t surface_audio_start(kmod_info_t *, void *) { return KERN_SUCCESS; }
extern "C" kern_return_t surface_audio_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
