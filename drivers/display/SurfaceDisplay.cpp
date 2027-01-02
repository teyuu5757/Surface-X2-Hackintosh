// SPDX-License-Identifier: BSD-2-Clause-Patent
// Surface Darwin. Adapted from third_party/snapdragon-hackintosh/stage1-kc/native-display/X1EGopDisplay.cpp
// (xnulinux XnuDisplay and Droid-VM/macOS-DroidVM, BSD-2-Clause-Patent).
// Single linear BGRA scanout. Only the M6 profile adds a gated panel service.
#include "IOMobileFramebufferABI.h"
#include "../../boot/SurfaceWindow.h"
#include "SurfaceScanout.h"
#include "DisplayStats.h"
#include "../../platform/Shared.h"
#include <IOKit/IOCommandGate.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/IOWorkLoop.h>
#include <kern/clock.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSString.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>
#include <sys/errno.h>
#include <sys/sysctl.h>
#ifdef M6_TABLET
#include "SurfacePanel.h"
#ifdef SURFACE_M7
#include "../../platform/InputSign.h"
#include "../../platform/Timeline.h"
#include "../gpu/SurfaceGPU.h"
#include "DisplayBoard.h"
#include "RateDriver.h"
#include "PanelRestDriver.h"
#include "ScreenHead.h"
#include "../../platform/Evidence.h"
#if M5_PORT == 3
#define SURFACE_SCREENS 1           // an external display beside the panel (ScreenHead.h)
#endif
#endif
#endif

#if M5_PORT != 2 && M5_PORT != 3
#error "GOP display requires the virtual or measured Surface storage boot"
#endif

// The 26C60 display layout is the one used by X1EGopDisplay.cpp.
// Preserve the earlier ABI for the existing 26B123 diagnostic guest.
static constexpr uint32_t kColorID = 100, kTimingID = 1000, kFastTimingID = 1001, kMidTimingID = 1002;     // 60 Hz, 120 Hz, 90 Hz
static constexpr uint32_t timingOf(unsigned hz) { return hz == 120 ? kFastTimingID : hz == 90 ? kMidTimingID : kTimingID; }
static constexpr uint32_t kFormatBGRA = 0x42475241, kFormatLosslessBGRA = 0x26424741;
static constexpr unsigned kSwapLayerCount = 4;
static constexpr size_t kHardwareStarted = 140;
#ifdef X1E_IOMFB_26C60
static constexpr size_t kDisplayWidth = 8624, kDisplayHeight = 8628;
static constexpr size_t kSystemPower = 8652, kClientPower = 8656, kPowered = 8660;
static constexpr size_t kCurrentSwap = 8192, kQueueFirst = 8200, kQueueLast = 8208;
static constexpr size_t kOnScreenSwapID = 8636, kSwapInfoHeld = 9114;
static constexpr size_t kSwapLayers = 1144, kSwapDrop = 1164, kMainSurface = 3336;
static constexpr size_t kNext = 4040, kPrevious = 4048;
static constexpr size_t kSwapInfoA = 1072, kSwapInfoB = 1136;
static_assert(kIomfbLegacySize == 0x23a0, "26C60 display ABI required");
#else
static constexpr size_t kDisplayWidth = 7152, kDisplayHeight = 7156;
static constexpr size_t kSystemPower = 7180, kClientPower = 7184, kPowered = 7188;
static constexpr size_t kCurrentSwap = 6720, kQueueFirst = 6728, kQueueLast = 6736;
static constexpr size_t kOnScreenSwapID = 7164, kSwapInfoHeld = 7634;
static constexpr size_t kSwapLayers = 984, kSwapDrop = 1004, kMainSurface = 2944;
static constexpr size_t kNext = 3384, kPrevious = 3392;
static constexpr size_t kSwapInfoA = 912, kSwapInfoB = 976;
static_assert(kIomfbLegacySize == 0x1de0, "26B123 display ABI required");
#endif
static constexpr size_t kSwapInfoTime = 264;

template <typename T> static T &at(void *base, size_t offset) {return *reinterpret_cast<T *>(static_cast<uint8_t *>(base) + offset);}

// Kernel interfaces of the collection's kexts with no header here.
void iomfbUpdateSwapInfoState(IOMobileFramebufferLegacy *, IOMFBSwapIORequest *, uint32_t)
    __asm("__ZN25IOMobileFramebufferLegacy28update_swap_info_state_gatedEP18IOMFBSwapIORequest24IOMFBSwapCompletionState");
bool iomfbSetDisplayRefreshProperties(IOMobileFramebufferLegacy *)
    __asm("__ZN25IOMobileFramebufferLegacy27setDisplayRefreshPropertiesEv");
void iomfbSwapInfoDispatch(IOMobileFramebufferLegacy *, void *)
    __asm("__ZN25IOMobileFramebufferLegacy31swap_info_notify_dispatch_gatedEPNS_12SwapInfoBlobE");
// The family's VBL bookkeeping (docs/iomfb-frameinfo-re.md): count +256, time +264 (get_current_absolute_time), interval +272 (since
// the previous call; the first call converts its argument, a period in ns). clear_up_swap_queue_gated sends those three to the type-5
// (vsync) subscribers; without it the interval is 0 there and swap_notify_dispatch_gated reports 16.67 ms (60 Hz).
void iomfbNoteVBL(IOMobileFramebufferLegacy *, unsigned int periodNs) __asm("__ZN25IOMobileFramebufferLegacy12note_vbl_ISREj");
IOReturn userClientSendAsyncResult(io_user_reference_t *reference, IOReturn, io_user_reference_t *args, UInt32 count, IOOptionBits)
    __asm("__ZN12IOUserClient28sendAsyncResult64WithOptionsEPyiS0_jj");   // protected in IOUserClient.h
#ifdef SURFACE_M7
// X1EGopDisplay.cpp, upstream eaa3489. Kernel object from the owned swap.
uint32_t ioSurfaceID(const IOSurface *) __asm("__ZNK9IOSurface12getSurfaceIDEv");
// XnuDisplay.cpp, upstream xnulinux 4dd4027: the values by which a display says
// that it waits for a frame itself, and the Metal front end that one is under way.
OSObject *ioSurfaceCopyValue(const IOSurface *, const char *, uint32_t *) __asm("__ZNK9IOSurface9copyValueEPKcPj");
int ioSurfaceSetValue(IOSurface *, const char *, const OSMetaClassBase *, uint32_t *)
    __asm("__ZN9IOSurface8setValueEPKcPK15OSMetaClassBasePj");
#endif
uint64_t ioSurfaceWidth(const IOSurface *) __asm("__ZNK9IOSurface8getWidthEv");
uint64_t ioSurfaceHeight(const IOSurface *) __asm("__ZNK9IOSurface9getHeightEv");
uint64_t ioSurfaceBytesPerRow(const IOSurface *) __asm("__ZNK9IOSurface14getBytesPerRowEv");
uint64_t ioSurfaceBaseOffset(const IOSurface *) __asm("__ZNK9IOSurface13getBaseOffsetEv");
uint32_t ioSurfacePixelFormat(const IOSurface *) __asm("__ZNK9IOSurface14getPixelFormatEv");
IOMemoryDescriptor *ioSurfaceMemory(const IOSurface *) __asm("__ZNK9IOSurface19getMemoryDescriptorEv");
uint32_t ioSurfacePlaneCount(const IOSurface *) __asm("__ZNK9IOSurface13getPlaneCountEv");
uint64_t ioSurfacePlaneOffset(const IOSurface *, uint32_t) __asm("__ZNK9IOSurface14getPlaneOffsetEj");
uint64_t ioSurfacePlaneBytesPerRow(const IOSurface *, uint32_t) __asm("__ZNK9IOSurface19getPlaneBytesPerRowEj");
uint64_t ioSurfacePlaneBytesPerElement(const IOSurface *, uint32_t) __asm("__ZNK9IOSurface23getPlaneBytesPerElementEj");
// IOAVVideoTimingData: per axis (horizontal, vertical) 32 bytes of which total +4, active +8, sync width +12, back porch +16,
// front porch +20, sync rate +24, sync polarity +28, then the pixel clock at +68 (IOAVVideoTimingElement's getters; the element keeps
// the data at +32).
OSObject *ioavTimingWithData(const void *data, uint32_t standardType, uint32_t timingStandard)
    __asm("__ZN22IOAVVideoTimingElement8withDataEPK19IOAVVideoTimingData16IOAVStandardType23IOAVVideoTimingStandard");
void ioavTimingSetColorElements(OSObject *, OSArray *) __asm("__ZN22IOAVVideoTimingElement16setColorElementsEP7OSArray");
OSObject *ioavColorWithCapabilities(uint32_t standardType, uint32_t depth, uint32_t encoding, uint32_t range, uint32_t eotf,
                                    uint32_t colorimetry, bool, const OSDictionary *, const OSDictionary *, const OSDictionary *,
                                    const OSSet *)
    __asm("__ZN21IOAVVideoColorElement16withCapabilitiesE16IOAVStandardTypej22IOAVVideoPixelEncoding26IOAVVideoColorDynamicRange"
          "18IOAVVideoColorEOTF20IOAVVideoColorimetrybPK12OSDictionaryS7_S7_PK5OSSet");

static bool appendNumber(OSDictionary *dictionary, const char *key, uint64_t value, unsigned bits = 32)
{
    OSNumber *number = OSNumber::withNumber(value, bits);
    bool done = number && dictionary->setObject(key, number);
    OSSafeReleaseNULL(number);
    return done;
}

static bool appendString(OSDictionary *dictionary, const char *key, const char *value)
{
    OSString *string = OSString::withCString(value);
    bool done = string && dictionary->setObject(key, string);
    OSSafeReleaseNULL(string);
    return done;
}

static bool appendDictionary(OSDictionary *dictionary, const char *key, OSDictionary *value)
{
    bool done = value && dictionary->setObject(key, value);
    OSSafeReleaseNULL(value);
    return done;
}

static OSDictionary *point(uint32_t x, uint32_t y)
{
    OSDictionary *dictionary = OSDictionary::withCapacity(3);
    if (dictionary && !(appendNumber(dictionary, "X", x) && appendNumber(dictionary, "Y", y)))
        OSSafeReleaseNULL(dictionary);
    return dictionary;
}


namespace surface6 {
// surface-screens=0 in the boot arguments leaves the external display out.
static bool screens()
{
#ifdef SURFACE_SCREENS
    unsigned v = 1;
    (void)PE_parse_boot_argn("surface-screens", &v, sizeof(v));
    return v;
#else
    return false;
#endif
}
}

class AppleParavirtGPU : public IOService {
    OSDeclareDefaultStructors(AppleParavirtGPU)
public:
    bool start(IOService *provider) override
    {
        if (!provider->getProperty("surface-gop") || !IOService::start(provider)) return false;
        // IOMobileFramebuffer.framework waits for as many displays, also for one with nothing in its socket (upstream, X1EExternalDisplay.h).
        setProperty("DisplayPortCount", surface6::screens() ? 2ULL : 1ULL, 32);
        registerService();
        return true;
    }
};
OSDefineMetaClassAndStructors(AppleParavirtGPU, IOService)

struct FrameInfo {
    uint32_t swapID;
    uint64_t words[5];
};
static_assert(sizeof(FrameInfo) == 48, "IOMFB frame notification");

surface6::DisplayStats surface6::displayStats;
surface6::Shared *surface6::shared;

#ifdef SURFACE_M7
// debug.surface_still. Reading: 0 a still picture keeps the refresh rate, 1 it may be shown 30 times a second, 2 it is now. Root may write 0 or 1.
static unsigned stillOff, stillNow, stillReady;
static int stillSwitch(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    const auto read = [](const unsigned &v) { return __atomic_load_n(&v, __ATOMIC_RELAXED); };
    const int now = !read(stillReady) || read(stillOff) ? 0 : read(stillNow) ? 2 : 1;
    int wanted = 0, err = SYSCTL_OUT(req, &now, sizeof(now));
    if (err || !req->newptr) return err;
    if ((err = SYSCTL_IN(req, &wanted, sizeof(wanted)))) return err;
    if (wanted != 0 && wanted != 1) return EINVAL;
    __atomic_store_n(&stillOff, unsigned(!wanted), __ATOMIC_RELAXED);
    return 0;
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_still, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, stillSwitch, "I", "Surface display: 30 Hz while the picture stands");
// debug.surface_follow: 1 the refresh follows what is shown (PanelFollow.h), as after every start since 27.3-1.1.20, 0 it does not. Reading: 0 off, 1 on, 2 on and slower than 120 Hz now, 3
// it is wanted and waits: for its proof, for the word on the disk, or for a display that is lit; below
// zero: this start does without it, and why (FollowProof.h). The first start of a version has it proven before the desktop is there (FollowNote.h). Only root may write it.
static unsigned followWanted = 1;
static int followNow;
static int followSwitch(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    int now = __atomic_load_n(&followNow, __ATOMIC_RELAXED);
    if (!now && __atomic_load_n(&followWanted, __ATOMIC_ACQUIRE)) now = 3;
    int wanted = 0, err = SYSCTL_OUT(req, &now, sizeof(now));
    if (err || !req->newptr) return err;
    if ((err = SYSCTL_IN(req, &wanted, sizeof(wanted)))) return err;
    if (wanted != 0 && wanted != 1) return EINVAL;
    __atomic_store_n(&followWanted, unsigned(wanted), __ATOMIC_RELEASE);
    return 0;
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_follow, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, followSwitch, "I", "Surface display: the refresh follows what is shown");
// debug.surface_shift (PanelShift.h): 1 the picture stands up to three pixels beside its place, and elsewhere every three minutes, 0 at its place. Every user may write it, for the control center does; it counts
// from the next frame on.
static int shiftSwitch(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    unsigned &on = m7::broker().shift.on;
    const int now = int(__atomic_load_n(&on, __ATOMIC_RELAXED));
    int wanted = 0, err = SYSCTL_OUT(req, &now, sizeof(now));
    if (err || !req->newptr) return err;
    if ((err = SYSCTL_IN(req, &wanted, sizeof(wanted)))) return err;
    if (wanted != 0 && wanted != 1) return EINVAL;
    __atomic_store_n(&on, unsigned(wanted), __ATOMIC_RELAXED);
    return 0;
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_shift, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED, nullptr, 0, shiftSwitch, "I", "Surface display: the picture moves a little, against wear");
// debug.surface_sizes: 0 the system hears that the display does not scale, and offers what it does without that, as after every start; 1 it hears of half the size up to four times, as
// a Mac's own display says (read on one with ioreg), and can offer larger text and more room. Root writes it. WindowServer asks when it starts, so it counts from the next login on; whether
// sooner is not known. What is shown does not depend on it (FramePlace.h).
static IOService *sizesOf;
static unsigned sizesOn;
static bool publishSizes(IOService *display, bool on)
{
    auto *limits = OSDictionary::withCapacity(2);
    const bool ok = limits && appendNumber(limits, "RGBLayer_MinScaleFraction", on ? surface6::FramePlace::shrink : 1) &&
                    appendNumber(limits, "RGBLayer_MaxScale", on ? surface6::FramePlace::enlarge : 1) && display->setProperty("IOMFBScalingLimits", limits);
    OSSafeReleaseNULL(limits);
    return ok;
}
static int sizesSwitch(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    const int now = int(__atomic_load_n(&sizesOn, __ATOMIC_RELAXED));
    int wanted = 0, err = SYSCTL_OUT(req, &now, sizeof(now));
    if (err || !req->newptr) return err;
    if ((err = SYSCTL_IN(req, &wanted, sizeof(wanted)))) return err;
    if (wanted != 0 && wanted != 1) return EINVAL;
    auto *display = __atomic_load_n(&sizesOf, __ATOMIC_ACQUIRE);
    if (!display) return ENXIO;
    if (!publishSizes(display, wanted)) return ENOMEM;
    __atomic_store_n(&sizesOn, unsigned(wanted), __ATOMIC_RELAXED);
    return 0;
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_sizes, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, sizesSwitch, "I", "Surface display: the system may offer other sizes of the desktop");
#endif

class SurfaceDisplay : public IOMobileFramebufferLegacy {
    OSDeclareDefaultStructors(SurfaceDisplay)
    PE_Video video = {};
    IOMemoryMap *mapping = nullptr;
    IOTimerEventSource *timer = nullptr;
#ifdef SURFACE_M7
    IOTimerEventSource *flipTimer = nullptr;
    static void turn(OSObject *, IOTimerEventSource *);
    // 27.3-0.0.2: 60 or 120 Hz, RateDriver.h.
    surface6::RateDriver *rate = nullptr;
    // 27.3-1.1.7: the panel sleeps while the display is dark, PanelRest.h.
    surface6::PanelRestDriver *panelRest = nullptr;
    unsigned switchRate(unsigned hz, bool force);
    bool offerRates();
    unsigned proveStill();
    void systemWillShutdown(IOOptionBits how) override
    {
        if (panelRest) panelRest->end();
        IOMobileFramebufferLegacy::systemWillShutdown(how);
    }
    void rest();
    // PanelFollow.h. ENDTIMER: a long refresh is to be ended then.
    IOTimerEventSource *endTimer = nullptr;
    unsigned followTicks = 0, followOdd = 0;
    static void endLong(OSObject *, IOTimerEventSource *);
    unsigned proveFollow(bool really);
    bool follow(bool usable, unsigned nowMs);
#endif
    bool isFar() const
    {
#ifdef SURFACE_SCREENS
        return far;
#else
        return false;
#endif
    }
    unsigned hz = 60;
    bool pumping = false;
    bool displayOn = false;
    unsigned ticks = 0;
#ifdef SURFACE_M7
    void stop(IOService *) override;
    m7::Broker &transfers = m7::broker();     // the GPU's service has it too (SurfaceGPU.h)
    m7::ScanBoard engine{};
#endif
#ifdef SURFACE_SCREENS
    // 27.3-0.10.2. FAR: this one is not the panel but the external display. The panel's makes it, once.
    m7::ScreenHead *far = nullptr;
    IOCommandGate *farGate = nullptr;
    bool farSeen = false;           // the system knows of it
    void makeFar(IOService *);
    bool startFar(IOService *);
    void joinFar();
    void offerFar();
    int farCall(unsigned what, const surface6::ScreenOffer *, unsigned mode);
    static IOReturn farDo(OSObject *, void *, void *, void *, void *);
    bool publishFar();
    bool blitFar(IOMFBSwapIORequest *);
    void tickFar();
#endif
    DisplayColorRemapMode colorRemap = static_cast<DisplayColorRemapMode>(0);
    static constexpr unsigned kSwapInfoRing = 6;
    FrameInfo swapInfo[kSwapInfoRing] = {};
    unsigned swapInfoRead = 0, swapInfoWrite = 0;

#ifdef M6_TABLET
    bool panelVerified = false;
    bool panelChecked = false;
#ifdef SURFACE_M7
    unsigned tintTold = 0;
#endif
    IOReturn set_brightness_gated(int) override;
    IOReturn swap_submit(IOMFBSwapRec *, IOUserClient *, unsigned *) override;
#endif
    bool publishMode();
    bool clean_queue_gated();
    void flushSwapInfo_gated();
    SurfaceScanout scan = {};
    bool blit(IOMFBSwapIORequest *);
    static void refresh(OSObject *, IOTimerEventSource *);
public:
    bool start(IOService *) override;
    void free() override;
    bool start_hardware() override;
    IOReturn stop_hardware_gated() override;
    IOReturn swap_begin_gated() override;
    IOReturn swap_wait(IOMobileFramebufferUserClient *, unsigned, unsigned, unsigned) override;
    IOReturn do_power_state_change_gated() override;
    uint64_t refreshNs(unsigned) const;
    IOReturn get_timing_attributes_gated(IOMFB::RefreshTimingAttributes *, bool) const override;
    IOReturn set_digital_out_mode(unsigned, unsigned) override;
    IOReturn get_dot_pitch(unsigned *pitch) override
    {
        if (!pitch) return kIOReturnBadArgument;
#ifdef SURFACE_SCREENS
        if (far) { const auto &o = far->offer; *pitch = o.widthMm ? unsigned((far->now().width * 254ull / 10 + o.widthMm / 2) / o.widthMm) : 96; return kIOReturnSuccess; }
#endif
        *pitch = M5_PORT == 2 ? 96 : 267;
        return kIOReturnSuccess;
    }
    IOReturn set_display_device(unsigned) override { return kIOReturnSuccess; }
    IOReturn verify_swap(IOMFBSwapIORequest *req) override
    {
        return req ? 1 : 0;
    }
    IOReturn get_gamma_table(IOMFBGammaTable *) override { return kIOReturnUnsupported; }
    IOReturn set_gamma_table(IOMFBGammaTable *) override { return kIOReturnSuccess; }
    IOReturn set_color_remap_mode(DisplayColorRemapMode mode) override
    {
        colorRemap = mode;
        return kIOReturnSuccess;
    }
    IOReturn get_color_remap_mode(DisplayColorRemapMode *mode) const override
    {
        if (!mode) return kIOReturnBadArgument;
        *mode = colorRemap;
        return kIOReturnSuccess;
    }
#ifdef M6_TABLET
    IOReturn set_matrix(unsigned where, const unsigned long long (*m)[3][3]) override
    {
        static_assert(sizeof(unsigned long long) == sizeof(uint64_t));
#ifdef SURFACE_SCREENS
        if (far) return IOMobileFramebufferLegacy::set_matrix(where, m);
#endif
        return surface6::SurfacePanel::matrix(where, reinterpret_cast<const uint64_t (*)[3][3]>(m));
    }
    IOReturn get_matrix(unsigned where, unsigned long long (*m)[3][3]) const override
    {
#ifdef SURFACE_SCREENS
        if (far) return IOMobileFramebufferLegacy::get_matrix(where, m);
#endif
        return surface6::SurfacePanel::matrix(where, reinterpret_cast<uint64_t (*)[3][3]>(m));
    }
#endif
    IOReturn swap_set_color_matrix(IOMFBColorFixedMatrix *m, IOMFBColorMatrixFunction function, unsigned index) override
    {
#ifdef SURFACE_M7
        // 27.3-1.1.2: the colour filters of Accessibility. The external display has no part for it, as for Night Shift.
#ifdef SURFACE_SCREENS
        if (far) return kIOReturnSuccess;
#endif
        if (static_cast<uint32_t>(function) == 2 && !index) return surface6::SurfacePanel::filter(m);
#endif
        return kIOReturnSuccess;
    }
    unsigned long long pointerWas[2]{};
    // Upstream XnuDisplay's cursor-position and visibility parameter.
    IOReturn set_parameter(IOMFBParameterName name, const unsigned long long *values, unsigned count) override
    {
#ifdef SURFACE_M7
#ifdef SURFACE_SCREENS
        if (!far)
#endif
        if (static_cast<uint32_t>(name) == 3 && values && count == 1) return surface6::SurfacePanel::filterFactor(values[0]);
#endif
        if (static_cast<uint32_t>(name) != UINT32_MAX)
            return IOMobileFramebufferLegacy::set_parameter(name, values, count);
        if (!values || count != 4) return kIOReturnBadArgument;
#ifdef SURFACE_M7
        // 27.3-1.1.11: a pointer that moves is a hand, and the processors hear of it at once.
        if (values[1] != pointerWas[0] || values[2] != pointerWas[1]) {
            pointerWas[0] = values[1];
            pointerWas[1] = values[2];
            surface6::InputSign::give(surface6::shared, unsigned(surface6::uptimeMs()));
        }
#endif
#ifdef SURFACE_SCREENS
        if (far) { far->move(static_cast<int16_t>(values[1]), static_cast<int16_t>(values[2]), !!values[3]); return kIOReturnSuccess; }
#endif
#ifdef SURFACE_M7
        if (scan.layer && scan.layer->advertised) {
            // rc26: nobody looks at a pointer that rests, so its first move wakes the
            // display's thread. Not on that thread here, and it may be waiting: only its timer is set.
            auto *wake = __atomic_load_n(&flipTimer, __ATOMIC_ACQUIRE);
            if (scan.layer->motion(values[1],values[2],!!values[3],transfers.trace.stamp()) && wake) wake->setTimeoutUS(20);
            return kIOReturnSuccess;
        }
#endif
        scan.moveCursor(static_cast<int16_t>(values[1]), static_cast<int16_t>(values[2]), !!values[3]);
        __asm__ volatile("dsb oshst" ::: "memory");
        return kIOReturnSuccess;
    }
    IOReturn swap_layer_map(IOMFBSwapIORequest *, unsigned) override { return kIOReturnSuccess; }
    IOReturn surface_layer_map(IOMFB::AP::DisplayedData *, unsigned, IOSurface *) override { return kIOReturnSuccess; }
    IOReturn surface_layer_unmap(IOMFB::AP::DisplayedData *, unsigned) override { return kIOReturnSuccess; }
    IOReturn factory_portal(void *, task *) override { return kIOReturnUnsupported; }
    IOReturn executeFactoryConfigurations_gated() override { return kIOReturnUnsupported; }
    IOReturn supported_frame_info(unsigned, unsigned *, char (*)[64], unsigned *) override { return kIOReturnUnsupported; }
    IOReturn set_notify_tag_mask_gated(IOMFB_NotificationType, IOMFBNotifyRequest *, unsigned) override;
    IOReturn set_frame_info_notification_state_gated(IOMFBNotifyRequest *, bool) override { return kIOReturnSuccess; }
    IOReturn do_swap_info_notify_gated(IOMFBNotifyRequest *, const SwapInfoBlob *) override;
    IOReturn notify_swap_done_gated(unsigned, ::SwapInfoBlob *, unsigned *, unsigned) override;
    IOReturn notify_crc_ready_gated(unsigned) override { return kIOReturnSuccess; }
    bool are_timings_enabled() const override { return false; }
};

// IOMobileFramebuffer.framework looks for this registry class on a
// paravirtualizedgraphics,gpu provider.
OSDefineMetaClassWithInit(SurfaceDisplay, IOMobileFramebufferLegacy, )
SurfaceDisplay::MetaClass::MetaClass() :
    OSMetaClass("AppleParavirtDisplay", SurfaceDisplay::superClass, sizeof(SurfaceDisplay)) {}
static_assert(sizeof(SurfaceDisplay) <= 16384, "the kernel's largest typed allocation (Broker.h)");
OSDefineDefaultStructors(SurfaceDisplay, IOMobileFramebufferLegacy)

bool SurfaceDisplay::publishMode()
{
#ifdef SURFACE_SCREENS
    if (far) return publishFar();
#endif
    const uint32_t w = video.v_width, h = video.v_height;
    const uint32_t dpi = M5_PORT == 2 ? 96 : 267;
    const uint32_t displaySerial = (w << 16) | h;
    bool two = false;
#ifdef SURFACE_M7
    two = rate && rate->both;
#endif
    // Pixel clock, active area and porches describe a mode for the system, they
    // are not the panel's. The first one is the one it takes by itself. With
    // both rates the order and the ID follow createDisplayAttributes() of
    // X1EGopDisplay.cpp (sqlsec eaa3489).
    auto element = [&](uint32_t rateHz) {
        const uint32_t timingData[20] = {
            0, w + 160, w, 32, 80, 48, 0, 1,
            0, h + 23, h, 6, 14, 3, uint32_t((1000000000ULL << 16) / refreshNs(rateHz)), 0,
            0, uint32_t(uint64_t(w + 160) * (h + 23) * 1000000000ULL / refreshNs(rateHz)), 0, 0
        };
        return ioavTimingWithData(timingData, 2, 4);
    };
    const uint32_t other = hz == 120 ? 60 : 120;
    bool three = false;
#ifdef SURFACE_M7
    three = two && rate->ninety && hz != 90;        // 27.3-1.1.8
#endif
    auto *timing = element(hz), *second = two ? element(other) : nullptr, *third = three ? element(90) : nullptr;
    auto *color = ioavColorWithCapabilities(2, 8, 0, 0, 0, 16, false, nullptr, nullptr, nullptr, nullptr);
    auto *colors = OSArray::withCapacity(1);
    auto *timingColors = OSArray::withCapacity(1);
    auto *modes = OSArray::withCapacity(3);
    auto *attrs = OSDictionary::withCapacity(16);
    auto *product = OSDictionary::withCapacity(8);
    auto *transport = OSDictionary::withCapacity(2);
    auto *limits = OSDictionary::withCapacity(5);
    auto *scaling = OSDictionary::withCapacity(2);
    auto *rgb = OSDictionary::withCapacity(3);
    // What the panel shows, for the system's colours. Built-in: the values of its own EDID (SDC423A, Samsung ATNA30DW05-0, as two owners of this
    // model have published it): red 0.6836 0.3164, green 0.2402 0.7139, blue 0.1396 0.0439, white 0.3125 0.3291. Until 27.3-0.1.14 it
    // was described as sRGB, which it goes far beyond, so all colours came out too strong. Anything else is sRGB.
    bool wide = false;
#ifdef M6_TABLET
    wide = panelVerified;
#endif
    auto *white = wide ? point(20480, 21568) : point(20493, 21561);
    auto *prefs = OSDictionary::withCapacity(1);
    bool ok = false;
    do {
        if (!timing || !color || !colors || !timingColors || !modes || !attrs || !product || !transport ||
            !limits || !scaling || !rgb || !white || !prefs) break;
        at<uint64_t>(timing, 16) = timingOf(hz);
        at<uint32_t>(timing, 24) = 2000;
        if ((two && !second) || (three && !third)) break;
        if (second) {
            at<uint64_t>(second, 16) = timingOf(other);
            at<uint32_t>(second, 24) = 1900;
        }
        if (third) {
            at<uint64_t>(third, 16) = kMidTimingID;
            at<uint32_t>(third, 24) = 1800;
        }
        at<uint64_t>(color, 16) = kColorID;
        at<uint32_t>(color, 24) = kColorID;
        if (!colors->setObject(color) || !timingColors->setObject(color) || !modes->setObject(timing)) break;
        ioavTimingSetColorElements(timing, timingColors);
        if (second) {
            if (!modes->setObject(second)) break;
            ioavTimingSetColorElements(second, timingColors);
        }
        if (third) {
            if (!modes->setObject(third)) break;
            ioavTimingSetColorElements(third, timingColors);
        }
        // Upstream XnuDisplay's single GOP mode, with this panel's size.
        if (!(appendDictionary(rgb, "Red", wide ? point(44800, 20736) : point(41943, 21627)) &&
              appendDictionary(rgb, "Green", wide ? point(15744, 46784) : point(19661, 39322)) &&
              appendDictionary(rgb, "Blue", wide ? point(9152, 2880) : point(9830, 3932)) &&
              appendNumber(white, "Gamma", 144179) &&
              attrs->setObject("DefaultWhitePoint", white) &&
              attrs->setObject("Chromaticity", rgb) &&
              attrs->setObject("DefaultColorSpaceIsSRGB", kOSBooleanFalse) &&
              attrs->setObject("SupportsPQEOTF", kOSBooleanFalse) &&
              attrs->setObject("SupportsStandby", kOSBooleanTrue) &&
              appendNumber(attrs, "ContinuousFrequencySupport", 3) &&
              appendString(product, "ManufacturerID", "SFD") &&
              appendNumber(product, "ProductID", 1) &&
              appendNumber(product, "SerialNumber", displaySerial) &&
              appendString(product, "ProductName", M5_PORT == 2 ?
                       "Surface Darwin Virtual Display" : "Surface Pro Display") &&
              attrs->setObject("ProductAttributes", product) &&
              appendNumber(attrs, "NativeFormatHorizontalPixels", w) &&
              appendNumber(attrs, "NativeFormatVerticalPixels", h) &&
              appendNumber(attrs, "MaxHorizontalImageSize", (w * 254 + 50 * dpi) / (100 * dpi)) &&
              appendNumber(attrs, "MaxVerticalImageSize", (h * 254 + 50 * dpi) / (100 * dpi)) &&
              appendNumber(attrs, "PreciseAspectRatio", (w << 16) / h) &&
              appendString(transport, "Upstream", "Other") &&
              appendString(transport, "Downstream", "Other") &&
              appendNumber(limits, "MaxSrcBufferWidth", 16384) &&
              appendNumber(limits, "MaxSrcBufferHeight", 16384) &&
              appendNumber(limits, "MaxSrcRectWidth", 8192) &&
              appendNumber(limits, "MaxSrcRectTotal", 0) &&
              appendNumber(limits, "IOMFBMaxCompressedSizeInBytes", 0) &&
              appendNumber(scaling, "RGBLayer_MinScaleFraction", 1) &&
              appendNumber(scaling, "RGBLayer_MaxScale", 1))) break;
        char uuid[40];
        snprintf(uuid, sizeof(uuid), "44726F69-6456-4D00-0000-%012x", displaySerial);
        bool external = true;
#ifdef M6_TABLET
        external = !panelVerified;
#endif
        ok = setProperty("DisplayAttributes", attrs) && setProperty("Transport", transport) &&
             setProperty("ColorElements", colors) && setProperty("TimingElements", modes) &&
             setProperty("IOMFBMaxSrcPixels", limits) && setProperty("IOMFBScalingLimits", scaling) &&
             setProperty("IOMFBUUID", uuid) && setProperty("ParavirtDisplayPrefs", prefs) &&
             setProperty("IOMFBSupportsICC", kOSBooleanFalse) && setProperty("external", external) &&
             setProperty("primary", 0ULL, 32);
#ifdef SURFACE_M7
        if (ok) __atomic_store_n(&sizesOf, static_cast<IOService *>(this), __ATOMIC_RELEASE);
#endif
    } while (false);
    OSSafeReleaseNULL(timing);
    OSSafeReleaseNULL(second);
    OSSafeReleaseNULL(third);
    OSSafeReleaseNULL(color);
    OSSafeReleaseNULL(colors);
    OSSafeReleaseNULL(timingColors);
    OSSafeReleaseNULL(modes);
    OSSafeReleaseNULL(attrs);
    OSSafeReleaseNULL(product);
    OSSafeReleaseNULL(transport);
    OSSafeReleaseNULL(limits);
    OSSafeReleaseNULL(scaling);
    OSSafeReleaseNULL(rgb);
    OSSafeReleaseNULL(white);
    OSSafeReleaseNULL(prefs);
    return ok && set_digital_out_mode(kColorID, timingOf(hz)) == kIOReturnSuccess &&
           iomfbSetDisplayRefreshProperties(this);
}

IOReturn SurfaceDisplay::set_digital_out_mode(unsigned color, unsigned timing)
{
#ifdef SURFACE_SCREENS
    if (far) {
        const unsigned i = timing - kTimingID;
        if (color != kColorID || timing < kTimingID || i >= far->offer.count) return kIOReturnBadArgument;
        // Another mode: the link's driver changes it, for the timing is its part. No picture until it is there.
        if (i != far->mode && farSeen && far->pipe.runs) {
            far->stay();
            if (auto *s = __atomic_load_n(&surface6::shared, __ATOMIC_ACQUIRE)) surface6::Shared::store(s->screen.wanted, i + 1);
        }
        far->mode = i;
        const auto &m = far->now();
        at<uint32_t>(this, kDisplayWidth) = m.width;
        at<uint32_t>(this, kDisplayHeight) = m.height;
        setProperty("DisplayWidth", m.width, 32);
        setProperty("DisplayHeight", m.height, 32);
        setProperty("DPTimingModeId", timing, 32);
        return kIOReturnSuccess;
    }
#endif
    bool known = timing == timingOf(hz);
#ifdef SURFACE_M7
    if (rate && rate->both && (timing == kTimingID || timing == kFastTimingID || (timing == kMidTimingID && rate->ninety))) {
        known = true;
        // On the display's thread: the change itself takes two refreshes and waits
        // for a flip under way, so it is left to the thread of the rate.
        __atomic_store_n(&rate->wanted, timing == kFastTimingID ? 120u : timing == kMidTimingID ? 90u : 60u, __ATOMIC_RELEASE);
    }
#endif
    if (color != kColorID || !known) return kIOReturnBadArgument;
    at<uint32_t>(this, kDisplayWidth) = video.v_width;
    at<uint32_t>(this, kDisplayHeight) = video.v_height;
    setProperty("DisplayWidth", video.v_width, 32);
    setProperty("DisplayHeight", video.v_height, 32);
    setProperty("DPTimingModeId", timing, 32);
    return kIOReturnSuccess;
}

// 27.3-0.9.12 and 0.9.13. How long a refresh is that is called WANTED Hz. The system times its pictures by the mode's rate (measured, 27.3-0.9.12: not by
// get_timing_attributes). Only for the panel whose timing has been read and is as measured (PanelRate.h); any other is taken at its word.
uint64_t SurfaceDisplay::refreshNs(unsigned wanted) const
{
#ifdef SURFACE_M7
    if (rate && rate->both && m7::PanelClock::refresh(wanted)) return m7::PanelClock::refresh(wanted);
#endif
    return 1000000000ULL / wanted;
}

IOReturn SurfaceDisplay::get_timing_attributes_gated(IOMFB::RefreshTimingAttributes *attrs, bool) const
{
    if (!attrs) return 0;
    auto *values = reinterpret_cast<uint64_t *>(attrs);
    uint64_t ns = refreshNs(hz);
#ifdef SURFACE_SCREENS
    if (far && far->now().milliHz()) ns = 1000000000000ull / far->now().milliHz();
#endif
    uint64_t period;
    nanoseconds_to_absolutetime(ns, &period);
    values[0] = values[2] = (ns << 32) / 1000000000ULL;
    values[1] = values[3] = period;
    values[4] = values[5] = 0;
    return 1;
}

#ifdef SURFACE_M7
void SurfaceDisplay::stop(IOService *provider)
{
#ifdef SURFACE_SCREENS
    if (far) { far->end(); IOMobileFramebufferLegacy::stop(provider); return; }
#endif
    m7::Broker::store(transfers.terminating,1);
    scan.leaveHardware();
    transfers.powered(false,false,true);
    m7::Broker::store(transfers.suspended,1);
    IOMobileFramebufferLegacy::stop(provider);
}
#endif

bool SurfaceDisplay::start(IOService *provider)
{
#ifdef SURFACE_SCREENS
    if (far) return startFar(provider);
#endif
    if (getPlatform()->getConsoleInfo(&video) != kIOReturnSuccess) return false;
    const uint64_t base = video.v_baseAddr & ~3ULL;
    const uint64_t w = video.v_width, h = video.v_height, stride = video.v_rowBytes;
    // The boot loader validates the console GOP and excludes its framebuffer
    // from the kernel allocation. Both builds use that handed-off address.
    if (video.v_depth != 32 || !w || !h || w > 8192 || h > 4320 ||
        stride > 65536 || !SurfaceVideoFits(base, stride, w, h, stride * h)) return false;
#if M5_PORT == 2
    if (base < 0x40000000ULL || base > 0x440000000ULL - stride * h) return false;
#else
    if (w != 2880 || h != 1920 || stride != 11520) return false;
#endif
    auto *memory = IOMemoryDescriptor::withPhysicalAddress(base, stride * h, kIODirectionOut);
    if (!memory) return false;
#if defined(SURFACE_M7) && M5_PORT == 3
    transfers.console=m7::consoleFrame();
#endif
    mapping = memory->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapWriteCombineCache);
    memory->release();
    if (!mapping || !mapping->getVirtualAddress() || mapping->getLength() < stride * h) return false;
    scan.width = w;
    scan.height = h;
    scan.row = stride;
    scan.output = reinterpret_cast<uint8_t *>(mapping->getVirtualAddress());
#ifdef SURFACE_M7
    scan.broker=&transfers;
    scan.follow();
#ifdef M6_TABLET
    scan.colour=surface6::SurfacePanel::colour();
#endif
    if (transfers.console) engine.connect(transfers);
    scan.layer=static_cast<m7::CursorLayer *>(IOMallocZero(sizeof(m7::CursorLayer)));
    __atomic_store_n(&transfers.layer,scan.layer,__ATOMIC_RELEASE);
#endif
    if (!IOMobileFramebufferLegacy::start(provider)) {
        IOLog("Surface display: the framebuffer family failed to start\n");
        return false;
    }
#ifdef SURFACE_M7
    surface6::milestone("SurfaceAtDisplay");
#endif
    IOLog("Surface display online %ux%u at %u Hz\n", display_width(), display_height(), hz);
#ifdef SURFACE_SCREENS
    if (surface6::screens()) makeFar(provider);
#endif
    return true;
}

#ifdef M6_TABLET
IOReturn SurfaceDisplay::set_brightness_gated(int value)
{
#ifdef SURFACE_SCREENS
    if (far) return IOMobileFramebufferLegacy::set_brightness_gated(value);
#endif
    return surface6::SurfacePanel::nits(value);
}

IOReturn SurfaceDisplay::swap_submit(IOMFBSwapRec *rec, IOUserClient *client, unsigned *out)
{
#ifdef SURFACE_SCREENS
    if (far) return IOMobileFramebufferLegacy::swap_submit(rec, client, out);
#endif
    const uint64_t nits = surface6::SurfacePanel::brightness(rec);
    const IOReturn result = IOMobileFramebufferLegacy::swap_submit(rec, client, out);
    if (result == kIOReturnSuccess) surface6::SurfacePanel::set(nits);
    return result;
}
#endif

void SurfaceDisplay::free()
{
#ifdef SURFACE_SCREENS
    if (far) {
        far->close();
        IODelete(far, m7::ScreenHead, 1);
        OSSafeReleaseNULL(farGate);
        IOMobileFramebufferLegacy::free();
        return;
    }
#endif
#ifdef M6_TABLET
    surface6::SurfacePanel::close(this);
#endif
#ifdef SURFACE_M7
    OSSafeReleaseNULL(flipTimer);
    OSSafeReleaseNULL(endTimer);
    engine.close();
    __atomic_store_n(&transfers.layer,static_cast<m7::CursorLayer *>(nullptr),__ATOMIC_RELEASE);
    if (scan.layer) IOFree(scan.layer,sizeof(m7::CursorLayer));
#endif
    if (scan.desktop) IOFree(scan.desktop, scan.width * scan.height * 4);
    if (scan.cursor) IOFree(scan.cursor, scan.cursorBytes);
    OSSafeReleaseNULL(mapping);
    IOMobileFramebufferLegacy::free();
}

static IOPMPowerState powerStates[] = {
    {1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {1, kIOPMDeviceUsable, kIOPMPowerOn, kIOPMPowerOn, 0, 0, 0, 0, 0, 0, 0, 0},
};

bool SurfaceDisplay::start_hardware()
{
#ifdef M6_TABLET
    // Publish the identity before WindowServer enumerates the framebuffer.
#ifdef SURFACE_SCREENS
    if (far) panelChecked = true;
#endif
    if (!panelChecked) {
        panelChecked = true;
        panelVerified = surface6::SurfacePanel::probe();
    }
#endif
    if (!publishMode()) {
        IOLog("Surface display cannot publish its timing\n");
        return false;
    }
    timer = IOTimerEventSource::timerEventSource(this, refresh);
    if (!timer || getWorkLoop()->addEventSource(timer) != kIOReturnSuccess) {
        OSSafeReleaseNULL(timer);
        return false;
    }
#ifdef SURFACE_M7
    // Without it a frame of the native route waits for the next refresh.
    // Made once and kept until free(): set_parameter() sets it from other threads.
    if (!flipTimer && !isFar()) __atomic_store_n(&flipTimer, IOTimerEventSource::timerEventSource(this, turn), __ATOMIC_RELEASE);
    if (flipTimer && getWorkLoop()->addEventSource(flipTimer) != kIOReturnSuccess)
        IOLog("Surface display: flips wait for the refresh\n");
    if (!endTimer && !isFar() && transfers.trace.data && (endTimer = IOTimerEventSource::timerEventSource(this, endLong))) {
        transfers.trace.data->pointer.who2 = this;
        transfers.trace.data->pointer.soon = [](void *p, unsigned us) {
            auto *self = static_cast<SurfaceDisplay *>(p);
            if (self->endTimer) self->endTimer->setTimeoutUS(us ? us : 1);
        };
    }
    if (endTimer && getWorkLoop()->addEventSource(endTimer) != kIOReturnSuccess) OSSafeReleaseNULL(endTimer);
#endif
    at<uint8_t>(this, kHardwareStarted) = 1;
    PMinit();
    getPlatform()->PMRegisterDevice(getProvider(), this);
    registerPowerDriver(this, powerStates, 2);
    hotPlug_notify(!isFar());
#ifdef SURFACE_SCREENS
    if (far) { timer->enable(); joinFar(); return true; }       // it ticks once a display is there
#endif
#ifdef M6_TABLET
    if (panelVerified) surface6::SurfacePanel::publish(this);
#endif
    timer->enable();
#ifdef SURFACE_M7
    if (flipTimer) flipTimer->enable();
    if (endTimer) endTimer->enable();
#endif
    timer->setTimeoutUS(1000000 / hz);
#ifdef SURFACE_M7
    if (panelVerified && !panelRest) panelRest = surface6::PanelRestDriver::begin();
    if (panelVerified && !rate) setProperty("SurfaceRateCap", 0ULL, 32);     // the program in the session knows the panel by it
    if (panelVerified && !rate) rate = surface6::RateDriver::begin({
        this, getWorkLoop(),
        [](OSObject *p, unsigned to, bool force) { return static_cast<SurfaceDisplay *>(p)->switchRate(to, force); },
        [](OSObject *p) { return static_cast<SurfaceDisplay *>(p)->offerRates(); },
        [](OSObject *p) {
            auto *self = static_cast<SurfaceDisplay *>(p);
            self->setProperty("DPTimingModeId", timingOf(self->hz), 32);
            iomfbSetDisplayRefreshProperties(self);
        },
        [](OSObject *p) { return static_cast<SurfaceDisplay *>(p)->displayOn && surface6::displayStats.frames; },
        [](OSObject *p) { return static_cast<SurfaceDisplay *>(p)->proveStill(); },
        [](OSObject *p, bool really) { return static_cast<SurfaceDisplay *>(p)->proveFollow(really); }, &followWanted, &followNow,
        [](OSObject *p, unsigned hz) {
            auto *self = static_cast<SurfaceDisplay *>(p);
            self->setProperty("SurfaceRateCap", hz, 32);
            self->messageClients(kIOMessageServicePropertyChange);
        }});
#endif
    return true;
}

#ifdef SURFACE_M7
// All on the display's own thread, for RateDriver.h. 0, or why not (PanelRate.h).
unsigned SurfaceDisplay::switchRate(unsigned to, bool force)
{
    using Why = m7::RateWhy;
    if (!rate) return Why::Busy;        // begin() has not returned yet
    const surface6::PanelRestDriver::Awake awake(panelRest);
    if (!awake) return Why::Off;            // not now: RateDriver.h comes again
    if (!rate->both && !force && displayOn) return Why::Late;
    if (m7::Broker::read(transfers.dpu.enabled) &&
        (m7::Broker::read(transfers.dpu.phase) == m7::Broker::InFlight || scan.pending ||
         engine.display.queued || engine.display.pending)) return Why::Busy;
    engine.display.unfollow();
    if (engine.display.stretched) engine.display.stretch(false);
    const unsigned why = rate->rate.change(rate->rate.timing(to), force);
    if (why == Why::Fine) hz = to;
    return why;
}

// Half a second on the display's own thread, once in a start and long before the desktop.
unsigned SurfaceDisplay::proveStill()
{
    const surface6::PanelRestDriver::Awake awake(panelRest);
    if (!rate || !awake || transfers.nativePending() || scan.pending || engine.display.queued || engine.display.pending) return m7::StillWhy::Busy;
    return rate->still.prove(*rate, rate->rate);
}

// The same for PanelFollow.h, in the first start of a version (FollowNote.h). If there was no moment for it then, as soon as there is one: the desktop stands for
// that time. REALLY: not only whether this is such a moment.
unsigned SurfaceDisplay::proveFollow(bool really)
{
    auto &d = engine.display;
    if (!rate->rest.ready) return m7::FollowWhy::Still;
    const surface6::PanelRestDriver::Awake awake(panelRest);
    if (!awake) return m7::FollowWhy::Busy;
    if (hz != 120 || (!displayOn && surface6::displayStats.frames) || d.follow.on || transfers.nativePending() || scan.pending || d.queued || d.pending) return m7::FollowWhy::Busy;
    if (!really) return m7::FollowWhy::Fine;
    if (d.stretched) d.stretch(false);
    return rate->proof.prove(*rate, rate->rate);
}

void SurfaceDisplay::endLong(OSObject *owner, IOTimerEventSource *)
{
    auto *self = static_cast<SurfaceDisplay *>(owner);
    if (self->engine.display.follow.on && self->engine.live()) self->engine.display.endLong();
}

// Once in a step. True: the refresh follows what is shown, and nobody else has it in hand.
bool SurfaceDisplay::follow(bool usable, unsigned nowMs)
{
    using Follow = m7::PanelFollow;
    auto &d = engine.display;
    auto &f = d.follow;
    auto *pace = transfers.trace.data ? transfers.trace.data->pointer.pace : nullptr;
    const auto refuse = [&](unsigned why) {
        d.unfollow();
        if (rate->refuseFollow(why)) IOLog("Surface display: the refresh follows no more in this start (%u)\n", why);
    };
    rate->following = &f;
    const bool wanted = usable && endTimer && (hz == 120 || hz == 90) && __atomic_load_n(&rate->followReady, __ATOMIC_ACQUIRE) && __atomic_load_n(&rate->followMay, __ATOMIC_ACQUIRE) && __atomic_load_n(&followWanted, __ATOMIC_ACQUIRE) && pace && pace->clock.period;
    if (wanted && !f.on) {
        if (d.stretched) d.stretch(false);
        f.begin(pace->clock.period, m7::PanelRate<surface6::RateDriver>::linesOf(hz), f.most ? f.most : unsigned(Follow::longest), d.get(d.frame));
        followTicks = 0;
        rate->set(m7::PanelRate<surface6::RateDriver>::clear, m7::PanelRate<surface6::RateDriver>::underrun);      // what ran dry before is not its doing
    } else if (!wanted) d.unfollow();
    if (f.on) {
        if (!d.followed(nowMs)) refuse(m7::FollowWhy::Latch);
        else if (!(++followTicks % 128) && rate->rate.dry()) refuse(m7::FollowWhy::Dry);
        else if (!(followTicks % 1024)) {
            if (f.odd - followOdd > 32) refuse(m7::FollowWhy::Odd);
            followOdd = f.odd;
        }
    }
    __atomic_store_n(&followNow, !rate->followReady && rate->followWhy != m7::FollowWhy::Off ? -int(rate->followWhy) : f.on ? 1 + f.slow : 0, __ATOMIC_RELAXED);
    if (f.on) return true;
    // A still picture needs the four steps again (PanelStill.h).
    if (!usable || !f.most || f.most == Follow::longest) return false;
    if (!d.queued && !d.pending && !d.waiting() && !scan.pending && !transfers.nativePending() && !d.relength(Follow::longest)) f.most = 0;
    return true;
}

// Once in a refresh: a picture that has not changed for a second is shown 30 times a second (PanelStill.h). The next flush ends that.
void SurfaceDisplay::rest()
{
    if (!rate || !rate->rest.ready) return;
    __atomic_store_n(&stillReady, 1u, __ATOMIC_RELAXED);
    auto &d = engine.display;
    if (__atomic_load_n(&rate->holds, __ATOMIC_ACQUIRE)) {          // the new rate is being measured: every refresh as long as it is by itself
        d.unfollow();
        if (d.stretched) d.stretch(false);
        rate->rest.quiet = 0;
        return;
    }
    const bool usable = displayOn && scan.ready && !scan.out && !pumping && m7::Broker::read(transfers.dpu.enabled) &&
        !(panelRest && panelRest->resting());       // a panel that has not come back yet (PanelRest.h)
    if (follow(usable, surface6::uptimeMs())) { __atomic_store_n(&stillNow, unsigned(d.stretched), __ATOMIC_RELAXED); return; }
    const bool may = usable && !scan.pending && !transfers.nativePending();
    rate->rest.off = __atomic_load_n(&stillOff, __ATOMIC_RELAXED);
    if (d.stretched && (!may || rate->rest.off)) d.stretch(false);
    const unsigned now = surface6::uptimeMs();
    if (rate->rest.tick(d.sent, may, d.stretched, hz, now) && d.stretch(true)) rate->rest.began(now);
    __atomic_store_n(&stillNow, unsigned(d.stretched), __ATOMIC_RELAXED);
}

// The system hears of both rates, before anybody has opened the display.
bool SurfaceDisplay::offerRates()
{
    if (displayOn) return false;
    rate->both = true;
    if (!publishMode()) rate->both = false;
    rate->wanted = 0;
    return rate->both;
}
#endif

IOReturn SurfaceDisplay::stop_hardware_gated()
{
#ifdef SURFACE_SCREENS
    if (far) {
        far->end();
        if (timer) {
            timer->cancelTimeout();
            timer->disable();
            getWorkLoop()->removeEventSource(timer);
            OSSafeReleaseNULL(timer);
        }
        at<uint8_t>(this, kHardwareStarted) = 0;
        return kIOReturnSuccess;
    }
#endif
#ifdef SURFACE_M7
    scan.leaveHardware();
    // rc17: the GPU's service outlives a display that its client has put
    // out; only system sleep suspends it (Broker.h).
    transfers.powered(at<uint32_t>(this, kSystemPower) != 0, at<uint32_t>(this, kClientPower) != 0, true);
#endif
#ifdef SURFACE_M7
    if (flipTimer) {
        flipTimer->cancelTimeout();
        flipTimer->disable();
        getWorkLoop()->removeEventSource(flipTimer);
    }
    if (endTimer) {
        endTimer->cancelTimeout();
        endTimer->disable();
        getWorkLoop()->removeEventSource(endTimer);
    }
#endif
    if (timer) {
        timer->cancelTimeout();
        timer->disable();
        getWorkLoop()->removeEventSource(timer);
        OSSafeReleaseNULL(timer);
    }
    at<uint8_t>(this, kHardwareStarted) = 0;
    // Nobody is left who could light it again.
    scan.comeBack();
#ifdef SURFACE_M7
    if (panelRest) panelRest->turn(false);
#endif
#ifdef M6_TABLET
    surface6::SurfacePanel::power(true);
#endif
    return kIOReturnSuccess;
}

IOReturn SurfaceDisplay::do_power_state_change_gated()
{
    const bool enabled = at<uint32_t>(this, kSystemPower) && at<uint32_t>(this, kClientPower);
#ifdef SURFACE_SCREENS
    if (far) {
        if (enabled == displayOn) return kIOReturnSuccess;
        displayOn = enabled;
        at<uint32_t>(this, kPowered) = enabled;
        far->lit(enabled);                                      // black; the link stays, so the display need not look for it again
        powerstate_notify(true, enabled);
        return kIOReturnSuccess;
    }
#endif
#ifdef SURFACE_M7
    // The GPU's driver takes the display as soon as powered() has told it that it is lit: the link and the picture's timing have to be there before.
    if (enabled && !displayOn && panelRest) panelRest->turn(false);
    if (!enabled) scan.leaveHardware();
    transfers.powered(at<uint32_t>(this, kSystemPower) != 0, at<uint32_t>(this, kClientPower) != 0);
#endif
    if (enabled != displayOn) {
        displayOn = enabled;
#ifdef SURFACE_M7
        // The first thing of all, and nobody is waited for: the Wi-Fi driver sees it with its next look.
        if (auto *s = __atomic_load_n(&surface6::shared, __ATOMIC_ACQUIRE); s && enabled) surface6::Shared::store(s->litAt, surface6::uptimeMs() | 1);
#endif
        at<uint32_t>(this, kPowered) = enabled;
#ifdef SURFACE_M7
        if (enabled) surface6::milestone("SurfaceAtLit");
#endif
        surface6::DisplayStats::add(enabled ? surface6::displayStats.on : surface6::displayStats.off);
        // Out: a black picture, then no light. On: first the picture. Until 27.3-0.1.14 the panel stayed lit with the last one.
        enabled ? scan.comeBack() : scan.goOut();
#ifdef M6_TABLET
        surface6::SurfacePanel::power(enabled);
#endif
        if (auto *s = __atomic_load_n(&surface6::shared, __ATOMIC_ACQUIRE)) surface6::Shared::store(s->dark, !enabled);
        powerstate_notify(true, enabled);
#ifdef SURFACE_M7
        if (!enabled && panelRest) panelRest->turn(true);
#endif
    }
    return kIOReturnSuccess;
}

void SurfaceDisplay::refresh(OSObject *owner, IOTimerEventSource *source)
{
    auto *self = static_cast<SurfaceDisplay *>(owner);
    if (!source || source != self->timer) return;
#ifdef SURFACE_SCREENS
    if (self->far) { self->tickFar(); return; }
#endif
    unsigned next = 1000000 / self->hz, period = 1000000000 / self->hz;
#ifdef SURFACE_M7
    auto *link = self->transfers.trace.data ? &self->transfers.trace.data->pointer : nullptr;
    auto *pace = link ? link->pace : nullptr;
    if (pace) pace->came(self->transfers.trace.stamp(), pace->tickAt, pace->tickLate, pace->tickMost);
    if (pace && pace->clock.period) period = pace->clock.period;
#endif
#ifdef M6_TABLET
#ifdef SURFACE_M7
    auto *layer=self->scan.layer;
    if (layer && self->displayOn && !self->pumping && self->scan.ready) {
        self->scan.serviceCursor();
        if (layer->advertised && layer->applyMotion(self->scan)) {
            __asm__ volatile("dsb oshst" ::: "memory");
        }
        self->scan.recolour();
        if (self->scan.tinted != self->tintTold || self->scan.tintless) {
            self->tintTold = self->scan.tinted;
            surface6::SurfacePanel::coloured(self->tintTold, self->scan.tintless);
        }
    }
#endif
#endif
#ifdef SURFACE_M7
    if (self->transfers.nativePending() || (self->scan.ready && self->scan.pointerWaits())) turn(self, self->flipTimer);
#endif
#ifdef SURFACE_M7
    self->rest();
#endif
    iomfbNoteVBL(self, period);
    if (!at<uint16_t>(self, kSwapInfoHeld)) self->flushSwapInfo_gated();
    self->swap_begin_gated();
    ++self->ticks;
    surface6::DisplayStats::add(surface6::displayStats.ticks);
#ifdef SURFACE_M7
    // rc26: the next tick at the end of the panel's visible lines, as XnuDisplay::dpuNextVBL
    // (sqlsec eaa3489) has it. Without the display engine the timer runs by itself as before.
    if (link && self->displayOn && link->tick) {
        const unsigned left = link->tick(self->transfers.dpu.board);
        if (left) next = left;
        // For whoever asks how long a picture has (GpuEase.h). Also with a refresh that varies: this is the beat of the system, not the panel's next refresh.
        if (pace) pace->clock.edge = left ? self->transfers.trace.stamp() + left : 0;
    }
    if (pace) pace->tickAt = self->transfers.trace.stamp() + next;
#endif
    if (source == self->timer) source->setTimeoutUS(next);
}

#ifdef SURFACE_M7
// rc22. A frame is copied by the GPU behind its rendering.
// This looks whether the copy has ended, flips to it, and starts the copy of a
// frame that waited for the flip before. On the display's own thread, as
// everything that touches the display engine.
void SurfaceDisplay::turn(OSObject *owner, IOTimerEventSource *source)
{
    auto *self = static_cast<SurfaceDisplay *>(owner);
    auto *pace = self->transfers.trace.data ? self->transfers.trace.data->pointer.pace : nullptr;
    if (pace) pace->came(self->transfers.trace.stamp(), pace->turnAt, pace->turnLate, pace->turnMost);
    const bool again = self->transfers.turnNative();
    // rc26: the pointer goes with a flip while there are any, and at once without.
    unsigned next = self->scan.pointerTurn();
    if (again && (!next || next > 400)) next = 400;
    if (pace) pace->turnAt = next && source ? self->transfers.trace.stamp() + next : 0;
    if (next && source) source->setTimeoutUS(next);
}
#endif

#ifdef SURFACE_M7
// 27.3-0.0.20. WindowServer swaps a frame when its commands are submitted
// (Broker::drawn), and IOSurface's fences know nothing of
// the GPU: as upstream's display (NativeGopDisplay.cpp, waitGpu) the frame is
// read when the GPU has written it. A program may have the GPU for seconds
// before that, and 30 seconds are what the GPU's driver allows any job
// (A830Rings::AloneNs); this ends when it gives the GPU up. A picture that is
// not done by then is shown as it is, or a desktop that changes no more would
// keep the frame before.
static void awaitGpu(m7::Broker &broker, const void *surface)
{
    auto *drawn = __atomic_load_n(&broker.drawn, __ATOMIC_ACQUIRE);
    if (!drawn || !surface) return;
    uint64_t from, to, ns;
    clock_get_uptime(&from);
    const bool done = drawn(surface, 31000000000ull);
    clock_get_uptime(&to);
    absolutetime_to_nanoseconds(to - from, &ns);
    surface6::displayStats.wait(unsigned(ns / 1000), done);
}
#endif

// Each prepared IOSurface is read only while the family owns the swap.
// Both mappings are released before reporting completion to the client.
struct SurfaceLayer {
    IOMemoryDescriptor *memory = nullptr;
    IOMemoryMap *map = nullptr;
    SurfaceScanout::Pixels pixels = {};

    uint64_t start = 0, span = 0;

    // The CPU's view of the pixels. rc22: a frame that the GPU copies does
    // without (LATER), and this is then only made where the CPU needs it.
    bool reach()
    {
        if (pixels.bytes) return true;
        if (!memory || map) return false;
        // 27.3-0.0.21: through the CPU's caches. WindowServer's surfaces are write-combined, and a mapping of the same kind was read at
        // 168 MB/s (27.3-0.0.20, measured: 132 ms a frame). The GPU's writes are snooped where that is needed (GpuSpace.h).
        // Upstream's display does the same (NativeGopDisplay.cpp, surfaceBytes), and takes the plain mapping where this is refused.
        map = memory->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapReadOnly | kIOMapCopybackCache);
        if (!map) map = memory->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapReadOnly);
        if (!map || !map->getVirtualAddress() || map->getLength() < span) return false;
        pixels.bytes = reinterpret_cast<const uint8_t *>(map->getVirtualAddress()) + start;
        return true;
    }

    bool open(IOSurface *src, uint32_t maxWidth, uint32_t maxHeight, bool later = false)
    {
        if (!src) return false;
        const uint32_t format = ioSurfacePixelFormat(src);
        uint64_t w = ioSurfaceWidth(src), h = ioSurfaceHeight(src);
        uint64_t base = ioSurfaceBaseOffset(src), stride = ioSurfaceBytesPerRow(src);
        if (!w || !h || w > maxWidth || h > maxHeight) return false;
        // Same as X1EGopDisplay: CPU Metal writes uncompressed BGRA pixels
        // into plane 0 of the '&BGA' IOSurface.
        if (format == kFormatLosslessBGRA) {
            if (ioSurfacePlaneCount(src) < 1 ||
                !SurfaceScanout::losslessValidBpe(ioSurfacePlaneBytesPerElement(src, 0))) return false;
            const uint64_t offset = ioSurfacePlaneOffset(src, 0);
            if (offset > UINT64_MAX - base) return false;
            base += offset;
            stride = SurfaceScanout::losslessLinearRowBytes(ioSurfacePlaneBytesPerRow(src, 0), w);
        } else if (format != kFormatBGRA) {
            return false;
        }
        auto *mem = ioSurfaceMemory(src);
        if (!mem || stride < w * 4 ||
            base > mem->getLength() || h > (mem->getLength() - base) / stride ||
            mem->prepare() != kIOReturnSuccess) return false;
        memory = mem;
        start = base; span = base + stride * h;
        pixels = {nullptr, stride, (uint32_t)w, (uint32_t)h};
#ifdef SURFACE_M7
        if (!later && !reach()) return false;
        // 27.3-1.1.4: also one of another size, where the blitter can take its rows; where it goes is for blit() to say. Nothing that could be a pointer.
        const bool own=w==m7::panelWidth && h==m7::panelHeight;
        const bool other=!own && (w>SurfaceScanout::cursorMax || h>SurfaceScanout::cursorMax) && !((stride | base)&63);
        if (other || (own && stride==m7::packedRow)) {
            auto &s=pixels.source;
            if (other) {s.width=unsigned(w);s.height=unsigned(h);s.row=unsigned(stride);}
            s.memory=mem;s.offset=base;
            // The kernel has already checked the plane offset, normalized
            // stride and descriptor bounds. Only this swap can grant access.
            s.layout=format==kFormatBGRA ? 1 :
                ioSurfacePlaneBytesPerRow(src,0)==stride ? 2:3;
            s.hold=[](void *p) {
                auto *md=static_cast<IOMemoryDescriptor *>(p);
                if (md->prepare()!=kIOReturnSuccess) return false;
                md->retain();
                return true;
            };
            s.drop=[](void *p) {
                auto *md=static_cast<IOMemoryDescriptor *>(p);
                md->complete();
                md->release();
            };
            s.segment=[](void *p,uint64_t off,unsigned &span) {
                auto *md=static_cast<IOMemoryDescriptor *>(p);
                IOByteCount length=0;
                uint64_t pa=md->getPhysicalSegment(off,&length,kIOMemoryMapperNone);
                span=length>m7::panelBytes ? m7::panelBytes:unsigned(length);
                return pa;
            };
        }
        return true;
#else
        return reach();
#endif
    }
    ~SurfaceLayer()
    {
        OSSafeReleaseNULL(map);
        if (memory) memory->complete();
    }
};

#ifdef SURFACE_SCREENS
// debug.surface_screen: how it is with the external display (ScreenHead.h, dump). Root reads it, and for finding a fault writes "w AT VALUE" (one of the
// engine's registers), "r AT N" (they are read with the next dump), "f COLOUR" (into all pictures) or "c N VALUE" (the interface's settings), in hexadecimal.
static m7::ScreenHead *theFar;
static int screenSwitch(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
    constexpr size_t room = 8192;
    auto *far = __atomic_load_n(&theFar, __ATOMIC_ACQUIRE);
    if (!far) return SYSCTL_OUT(req, "none", 5);
    if (proc_suser(current_proc())) return EPERM;
    if (req->newptr) {
        char word[40]{};
        if (req->newlen >= sizeof(word)) return EINVAL;
        if (const int rc = SYSCTL_IN(req, word, req->newlen)) return rc;
        char *end = word + 1;
        const unsigned a = unsigned(strtoul(end, &end, 16)), v = unsigned(strtoul(end, &end, 16));
        return far->poke(word[0], a, v) ? 0 : EINVAL;
    }
    auto *text = static_cast<char *>(IOMallocZero(room));
    if (!text) return ENOMEM;
    const size_t n = far->dump(text, room);
    const int err = SYSCTL_OUT(req, text, (n < room ? n : room - 1) + 1);
    IOFree(text, room);
    return err;
}
SYSCTL_OID_MANUAL(_debug, OID_AUTO, surface_screen, CTLTYPE_STRING | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, screenSwitch, "A", "Surface display: the external one");
// The external display's part of all that. How it is described follows upstream's createDisplayAttributes for its second screen (X1EGopDisplay.cpp,
// X1EExternalDisplay.h, sqlsec eaa3489).
void SurfaceDisplay::makeFar(IOService *provider)
{
    auto *display = OSTypeAlloc(SurfaceDisplay);
    auto *properties = OSDictionary::withCapacity(8);
    bool good = display && properties && display->init(properties);
    OSSafeReleaseNULL(properties);
    if (good && (display->far = IONew(m7::ScreenHead, 1))) {
        bzero(static_cast<void *>(display->far), sizeof(m7::ScreenHead));
        display->far = new (display->far) m7::ScreenHead;
        display->far->board = &engine;
    } else good = false;
    if (good) {
        display->setProperty("IOClass", "AppleParavirtDisplay");
        display->setProperty("IOProviderClass", "AppleParavirtGPU");
        display->setProperty("IOMatchCategory", "SurfaceScreen");
        display->setLocation("1");
        good = display->attach(provider);
        if (good && !display->start(provider)) { display->detach(provider); good = false; }
    }
    // The system would wait for the second one for ever.
    if (good) IOLog("Surface display: a second one is registered, %s\n", display->getWorkLoop() == getWorkLoop() ? "on the panel's thread" : "on a thread of its own");
    if (!good) { IOLog("Surface display: no external display in this start\n"); provider->setProperty("DisplayPortCount", 1ULL, 32); OSSafeReleaseNULL(display); }
}
bool SurfaceDisplay::startFar(IOService *provider)
{
    if (!far->ready()) return false;
    // Until there is one: something to be described by.
    auto &o = far->offer;
    o.mode[0] = {148500, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, false, false};
    o.count = 1;
    strlcpy(o.maker, "SFD", sizeof(o.maker));
    strlcpy(o.name, "Display", sizeof(o.name));
    o.serial = 2;
    hz = 60;
    if (!IOMobileFramebufferLegacy::start(provider)) return false;
    __atomic_store_n(&theFar, far, __ATOMIC_RELEASE);
    return true;
}
// Now the link's driver may call. The words that both share are there when the platform's driver is.
void SurfaceDisplay::joinFar()
{
    if (!farGate) {
        farGate = IOCommandGate::commandGate(this);
        if (!farGate || getWorkLoop()->addEventSource(farGate) != kIOReturnSuccess) { OSSafeReleaseNULL(farGate); return; }
        farGate->enable();
    }
    (void)surface6::launch<SurfaceDisplay, &SurfaceDisplay::offerFar>(this);
}
void SurfaceDisplay::offerFar()
{
    surface6::Shared *s = nullptr;
    for (unsigned i = 0; i < 600 && !(s = __atomic_load_n(&surface6::shared, __ATOMIC_ACQUIRE)); ++i) IOSleep(100);
    if (!s) return;
    far->told = &s->screen;
    s->screen.begin = [](void *p, const surface6::ScreenOffer *o, unsigned i) { return static_cast<SurfaceDisplay *>(p)->farCall(0, o, i); };
    s->screen.online = [](void *p, const surface6::ScreenOffer *o, unsigned i) { return static_cast<SurfaceDisplay *>(p)->farCall(1, o, i); };
    s->screen.end = [](void *p, bool gone) { (void)static_cast<SurfaceDisplay *>(p)->farCall(gone ? 3 : 2, nullptr, 0); };
    __atomic_store_n(&s->screen.who, static_cast<void *>(this), __ATOMIC_RELEASE);
}
int SurfaceDisplay::farCall(unsigned what, const surface6::ScreenOffer *o, unsigned i)
{
    int result = surface6::ScreenShare::NoOne;
    (void)farGate->runAction(farDo, reinterpret_cast<void *>(uintptr_t(what)), const_cast<surface6::ScreenOffer *>(o), reinterpret_cast<void *>(uintptr_t(i)), &result);
    return result;
}
IOReturn SurfaceDisplay::farDo(OSObject *owner, void *a, void *b, void *c, void *d)
{
    auto *self = static_cast<SurfaceDisplay *>(owner);
    auto &f = *self->far;
    auto &result = *static_cast<int *>(d);
    const auto *o = static_cast<const surface6::ScreenOffer *>(b);
    const unsigned i = unsigned(uintptr_t(c));
    result = 0;
    switch (unsigned(uintptr_t(a))) {
    case 0:
        result = f.begin(*o, i);
        break;
    case 1: {
        const bool before = self->farSeen;
        self->farSeen = false;                                  // publishFar() chooses the mode that runs already
        const bool good = self->publishFar();
        self->farSeen = true;
        if (!good) { result = surface6::ScreenShare::Refused; break; }
        if (!before) self->hotPlug_notify(1);
        f.go();
        if (!self->displayOn && before) f.lit(false);
        if (self->timer) self->timer->setTimeoutUS(1000);
        break;
    }
    default:
        if (unsigned(uintptr_t(a)) == 3 && self->farSeen) { self->farSeen = false; self->hotPlug_notify(0); }
        f.end(unsigned(uintptr_t(a)) == 2);
        if (self->timer) self->timer->cancelTimeout();
    }
    return kIOReturnSuccess;
}
bool SurfaceDisplay::publishFar()
{
    const auto &o = far->offer;
    const auto &now = far->now();
    const bool coloured = o.red[0] && o.green[1] && o.blue[0] && o.blue[1] && o.white[1];
    auto *color = ioavColorWithCapabilities(2, 8, 0, 0, 0, 16, false, nullptr, nullptr, nullptr, nullptr);
    auto *colors = OSArray::withCapacity(1), *timingColors = OSArray::withCapacity(1), *modes = OSArray::withCapacity(o.count);
    auto *attrs = OSDictionary::withCapacity(16), *product = OSDictionary::withCapacity(8), *transport = OSDictionary::withCapacity(2);
    auto *limits = OSDictionary::withCapacity(5), *scaling = OSDictionary::withCapacity(2), *rgb = OSDictionary::withCapacity(3), *prefs = OSDictionary::withCapacity(1);
    auto *white = coloured ? point(o.white[0], o.white[1]) : point(20493, 21561);
    bool ok = color && colors && timingColors && modes && attrs && product && transport && limits && scaling && rgb && prefs && white;
    if (ok) {
        at<uint64_t>(color, 16) = kColorID;
        at<uint32_t>(color, 24) = kColorID;
        ok = colors->setObject(color) && timingColors->setObject(color);
    }
    for (unsigned i = 0; ok && i < o.count; ++i) {
        const auto &m = o.mode[i];
        const uint32_t data[20] = {
            0, m.hTotal, m.width, uint32_t(m.hEnd - m.hStart), uint32_t(m.hTotal - m.hEnd), uint32_t(m.hStart - m.width), 0, !m.hLow,
            0, m.vTotal, m.height, uint32_t(m.vEnd - m.vStart), uint32_t(m.vTotal - m.vEnd), uint32_t(m.vStart - m.height),
            uint32_t((uint64_t(m.milliHz()) << 16) / 1000), !m.vLow, 0, m.kHz * 1000, 0, 0};
        auto *timing = ioavTimingWithData(data, 2, 4);
        if (!(ok = timing)) break;
        at<uint64_t>(timing, 16) = kTimingID + i;
        at<uint32_t>(timing, 24) = 2000 - i * 100;
        ioavTimingSetColorElements(timing, timingColors);
        ok = modes->setObject(timing);
        timing->release();
    }
    char uuid[40];
    snprintf(uuid, sizeof(uuid), "44726F69-6456-4D01-%04x-%012x", o.product, o.serial ? o.serial : 1);
    ok = ok && appendDictionary(rgb, "Red", coloured ? point(o.red[0], o.red[1]) : point(41943, 21627)) &&
         appendDictionary(rgb, "Green", coloured ? point(o.green[0], o.green[1]) : point(19661, 39322)) &&
         appendDictionary(rgb, "Blue", coloured ? point(o.blue[0], o.blue[1]) : point(9830, 3932)) && appendNumber(white, "Gamma", 144179) &&
         appendString(product, "ManufacturerID", o.maker) && appendNumber(product, "ProductID", o.product) && appendNumber(product, "SerialNumber", o.serial) &&
         appendString(product, "ProductName", o.name) && appendNumber(product, "WeekOfManufacture", o.week) && appendNumber(product, "YearOfManufacture", o.year) &&
         attrs->setObject("ProductAttributes", product) && attrs->setObject("DefaultWhitePoint", white) && attrs->setObject("Chromaticity", rgb) &&
         attrs->setObject("DefaultColorSpaceIsSRGB", kOSBooleanFalse) && attrs->setObject("SupportsPQEOTF", kOSBooleanFalse) && attrs->setObject("SupportsStandby", kOSBooleanTrue) &&
         appendNumber(attrs, "ContinuousFrequencySupport", 3) && appendNumber(attrs, "NativeFormatHorizontalPixels", o.mode[0].width) &&
         appendNumber(attrs, "NativeFormatVerticalPixels", o.mode[0].height) && appendNumber(attrs, "MaxHorizontalImageSize", (o.widthMm + 5) / 10) &&
         appendNumber(attrs, "MaxVerticalImageSize", (o.heightMm + 5) / 10) && appendNumber(attrs, "PreciseAspectRatio", (uint64_t(o.mode[0].width) << 16) / o.mode[0].height) &&
         appendString(transport, "Upstream", "DisplayPort") && appendString(transport, "Downstream", "DisplayPort") && appendNumber(limits, "MaxSrcBufferWidth", 16384) &&
         appendNumber(limits, "MaxSrcBufferHeight", 16384) && appendNumber(limits, "MaxSrcRectWidth", 8192) && appendNumber(limits, "MaxSrcRectTotal", 0) &&
         appendNumber(limits, "IOMFBMaxCompressedSizeInBytes", 0) && appendNumber(scaling, "RGBLayer_MinScaleFraction", 1) && appendNumber(scaling, "RGBLayer_MaxScale", 1) &&
         setProperty("DisplayAttributes", attrs) && setProperty("Transport", transport) && setProperty("ColorElements", colors) && setProperty("TimingElements", modes) &&
         setProperty("IOMFBMaxSrcPixels", limits) && setProperty("IOMFBScalingLimits", scaling) && setProperty("IOMFBUUID", uuid) && setProperty("ParavirtDisplayPrefs", prefs) &&
         setProperty("IOMFBSupportsICC", kOSBooleanFalse) && setProperty("external", true) && setProperty("primary", 1ULL, 32);
    OSSafeReleaseNULL(color); OSSafeReleaseNULL(colors); OSSafeReleaseNULL(timingColors); OSSafeReleaseNULL(modes); OSSafeReleaseNULL(attrs); OSSafeReleaseNULL(product);
    OSSafeReleaseNULL(transport); OSSafeReleaseNULL(limits); OSSafeReleaseNULL(scaling); OSSafeReleaseNULL(rgb); OSSafeReleaseNULL(prefs); OSSafeReleaseNULL(white);
    hz = now.hz() ? now.hz() : 60;
    return ok && set_digital_out_mode(kColorID, kTimingID + far->mode) == kIOReturnSuccess && iomfbSetDisplayRefreshProperties(this);
}
bool SurfaceDisplay::blitFar(IOMFBSwapIORequest *request)
{
    const uint8_t layers = at<uint8_t>(request, kSwapLayers);
    const auto &m = far->now();
    bool any = false;
    if (layers & 2u) {
        auto *image = at<IOSurface *>(request, kMainSurface + 8);
        SurfaceLayer cursor;
        int32_t x = 0, y = 0;
        const auto *p = reinterpret_cast<const uint8_t *>(request);
        memcpy(&x, p + 97, sizeof(x));
        memcpy(&y, p + 101, sizeof(y));
        const bool there = image && cursor.open(image, scan.cursorMax, scan.cursorMax);
        if (there) awaitGpu(transfers, image);
        far->draw(there ? cursor.pixels.bytes : nullptr, cursor.pixels.w, cursor.pixels.h, cursor.pixels.stride);
        far->move(x, y, there);
        any = true;
    }
    for (unsigned layer = 0; layer < kSwapLayerCount; ++layer) {
        if (layer == 1 || !(layers & (1u << layer))) continue;
        auto *image = at<IOSurface *>(request, kMainSurface + layer * sizeof(IOSurface *));
        if (!image || ioSurfaceWidth(image) != m.width || ioSurfaceHeight(image) != m.height) continue;
        SurfaceLayer main;
        if (!far->live || !displayOn || !main.open(image, m.width, m.height)) break;
        awaitGpu(transfers, image);
        any = far->show(main.pixels.bytes, main.pixels.stride);
        break;
    }
    return any;
}
void SurfaceDisplay::tickFar()
{
    if (!farSeen) return;
    far->look();
    const auto &m = far->now();
    const unsigned mHz = m.milliHz() ? m.milliHz() : 60000, period = unsigned(1000000000ull / mHz);
    iomfbNoteVBL(this, unsigned(1000000000000ull / mHz));
    if (!at<uint16_t>(this, kSwapInfoHeld)) flushSwapInfo_gated();
    swap_begin_gated();
    unsigned next = far->live ? far->pipe.left() + 100 : period;
    if (next < period / 4) next += period;
    timer->setTimeoutUS(next);
}
#endif

bool SurfaceDisplay::blit(IOMFBSwapIORequest *request)
{
#ifdef SURFACE_SCREENS
    if (far) return blitFar(request);
#endif
    const uint8_t layers = at<uint8_t>(request, kSwapLayers);
    surface6::displayStats.swapped(layers);
    SurfaceLayer main, cursor;
    int32_t x = 0, y = 0;
    // The upstream driver selects the desktop by surface size. With the
    // GOP's 1:1 scaling limits the main surface must match the scanout,
    // or it has a place of its own there (FramePlace.h).
    IOSurface *desktop = nullptr;
    surface6::FramePlace place{};
    for (unsigned layer = 0; layer < kSwapLayerCount; ++layer) {
        if (layer == 1 || !(layers & (1u << layer))) continue;
        auto *image = at<IOSurface *>(request, kMainSurface + layer * sizeof(IOSurface *));
        if (image && ioSurfaceWidth(image) == scan.width && ioSurfaceHeight(image) == scan.height &&
            (ioSurfacePixelFormat(image) == kFormatBGRA || ioSurfacePixelFormat(image) == kFormatLosslessBGRA)) {
            desktop = image;
            break;
        }
    }
    if (auto *image = !desktop && layers & 1u ? at<IOSurface *>(request, kMainSurface) : nullptr) {
        const uint64_t w = ioSurfaceWidth(image), h = ioSurfaceHeight(image);
        const uint32_t format = ioSurfacePixelFormat(image);
        surface6::FramePlace::Box told;         // unaligned in the swap, as the pointer's below
        memcpy(&told, reinterpret_cast<const uint8_t *>(request) + 81, sizeof(told));
        if (format == kFormatBGRA || format == kFormatLosslessBGRA) place = surface6::FramePlace::of(w, h, scan.width, scan.height, told);
        if (place.width) desktop = image;
        surface6::displayStats.other(place.width ? place.scaled ? 2 : 1 : 0, w, h, format, told.x, told.y);
    }
    const uint32_t mostW = place.scaled ? scan.width * surface6::FramePlace::shrink : scan.width, mostH = place.scaled ? scan.height * surface6::FramePlace::shrink : scan.height;
#ifdef SURFACE_M7
    bool mainReady = desktop && main.open(desktop, mostW, mostH, transfers.nativeReady());
#else
    const bool mainReady = desktop && main.open(desktop, mostW, mostH);
#endif
    if (mainReady) {
        scan.coming = place;
#ifdef SURFACE_M7
        main.pixels.source.left = unsigned(place.left);
        main.pixels.source.top = unsigned(place.top);
        main.pixels.source.shownWidth = unsigned(place.width);
        main.pixels.source.shownHeight = unsigned(place.height);
#endif
    }
    bool cursorReady = false;
    if (layers & 2u) {
        auto *image = at<IOSurface *>(request, kMainSurface + 8);
        cursorReady = !image || cursor.open(image, scan.cursorMax, scan.cursorMax);
#ifdef SURFACE_M7
        awaitGpu(transfers, image);
        if (scan.layer) scan.layer->recordSwap(image!=nullptr,cursorReady);
#endif
        // Cursor coordinates are unaligned in the pinned swap layout.
        const auto *p = reinterpret_cast<const uint8_t *>(request);
        memcpy(&x, p + 97, sizeof(x));
        memcpy(&y, p + 101, sizeof(y));
        // Over a scaled desktop the pointer has another size than its picture, and its plane does not scale.
        if (image && cursorReady && (mainReady ? place : scan.place).scaled) {
            int32_t size[2];
            memcpy(size, p + 105, sizeof(size));
            if (size[0] > 0 && size[1] > 0) { cursor.pixels.shownW = uint32_t(size[0]); cursor.pixels.shownH = uint32_t(size[1]); }
        }
    }
    if (!mainReady && !cursorReady) return false;
    if (!scan.desktop) scan.desktop = static_cast<uint8_t *>(IOMalloc(scan.width * scan.height * 4));
    if (!scan.cursor) scan.cursor = static_cast<uint8_t *>(IOMalloc(scan.cursorBytes));
    if (!scan.desktop || !scan.cursor) return false;
    // Match the upstream GOP handoff when WindowServer supplies its first
    // desktop frame. Avoid painting kernel console text over the scanout.
    if (mainReady && !surface6::displayStats.frames) {
        PE_initialize_console(nullptr, kPEDisableScreen);
    }
    uint64_t before = 0;
    if (mainReady) clock_get_uptime(&before);
#ifdef SURFACE_M7
    if (scan.layer && scan.layer->advertised) scan.layer->applyMotion(scan);
#endif
#ifdef SURFACE_M7
    bool queued = false;
    if (mainReady) {
        if (!main.pixels.bytes) {
            queued = scan.presentQueued(main.pixels, cursorReady ? &cursor.pixels : nullptr);
            // Not this time: the CPU's view, and the way of every other frame.
            if (!queued && !main.reach()) mainReady = false;
            if (!queued) surface6::DisplayStats::add(surface6::displayStats.unqueued);
        }
        if (!queued) {
            transfers.finishNative();
            awaitGpu(transfers, desktop);
        }
        else if (flipTimer) flipTimer->setTimeoutUS(400);
    }
    scan.present(mainReady ? &main.pixels : nullptr, cursorReady ? &cursor.pixels : nullptr, x, y, queued);
    if (!queued && flipTimer && scan.pointerWaits()) flipTimer->setTimeoutUS(100);
#else
    scan.present(mainReady ? &main.pixels : nullptr, cursorReady ? &cursor.pixels : nullptr, x, y);
#endif
    __asm__ volatile("dsb oshst" ::: "memory");
    if (mainReady) {
#ifdef SURFACE_M7
        if (scan.layer) m7::CursorLayer::count(scan.layer->frames);
#endif
        uint64_t now, ns;
        clock_get_uptime(&now);
        absolutetime_to_nanoseconds(now-before, &ns);
        surface6::displayStats.frame(unsigned(ns/1000), ioSurfacePixelFormat(desktop) == kFormatLosslessBGRA);
        if (auto *s = __atomic_load_n(&surface6::shared, __ATOMIC_ACQUIRE)) surface6::DisplayStats::add(s->frames);
        // tests/system/run_desktop.py waits for this one.
        if (surface6::displayStats.frames == 1) IOLog("Surface M5 GOP first BGRA frame\n");
    }
    return true;
}

bool SurfaceDisplay::clean_queue_gated()
{
    using Request = IOMFBSwapIORequest;
    if (at<Request *>(this, kCurrentSwap) || !at<Request *>(this, kQueueFirst) ||
        dropObsoleteSwaps_gated()) return false;
    dropNoOpSwaps_gated();
    dropAbortedSwaps_gated(false);
    dropDummySwaps_gated();
    return at<Request *>(this, kQueueFirst) != nullptr;
}

IOReturn SurfaceDisplay::swap_begin_gated()
{
    using Request = IOMFBSwapIORequest;
    if (!timer) return kIOReturnNotReady;
    if (pumping) return kIOReturnSuccess;
    pumping = true;
    while (clean_queue_gated()) {
        auto &first = at<Request *>(this, kQueueFirst);
        auto *request = first;
        // As in XnuDisplay, detach the current family-owned TAILQ entry.
        auto *next = at<Request *>(request, kNext);
        auto **previous = at<Request **>(request, kPrevious);
        if (previous != &first) {
            pumping = false;
            return kIOReturnError;
        }
        at<Request *>(this, kCurrentSwap) = request;
        iomfbUpdateSwapInfoState(this, request, 2);
        if (next) at<Request **>(next, kPrevious) = previous;
        else at<Request **>(this, kQueueLast) = previous;
        first = next;
        if (!(at<uint32_t>(request, kSwapDrop) & ~8u)) {
            // Upstream completes even a swap with no desktop or cursor
            // surface. Only drop requests the family marked as dropped.
            if (!blit(request) && !isFar()) surface6::DisplayStats::add(surface6::displayStats.empty);
            swap_complete_gated();
        } else {
            dropSwap_gated(request, false);
        }
    }
    pumping = false;
    return kIOReturnSuccess;
}

// Upstream XnuDisplay's swap_wait contract for a copied GOP scanout:
// a completed surface is immediately reusable by CoreAnimation.
IOReturn SurfaceDisplay::swap_wait(IOMobileFramebufferUserClient *client, unsigned swapID,
                                  unsigned options, unsigned timeout)
{
    IOReturn result = IOMobileFramebufferLegacy::swap_wait(client, swapID, options, timeout);
    if (result == kIOReturnBusy && timeout == 0 &&
        (swapID == at<uint32_t>(this, kOnScreenSwapID) ||
         (!at<IOMFBSwapIORequest *>(this, kCurrentSwap) && !at<IOMFBSwapIORequest *>(this, kQueueFirst)))) {
        if (!isFar()) surface6::DisplayStats::add(surface6::displayStats.reused);
        return kIOReturnSuccess;
    }
    return result;
}

IOReturn SurfaceDisplay::set_notify_tag_mask_gated(IOMFB_NotificationType type,
                                                    IOMFBNotifyRequest *request, unsigned mask)
{
    if (!request || type != 3) return kIOReturnBadArgument;
    at<uint32_t>(request, 120) = mask;
    return kIOReturnSuccess;
}

IOReturn SurfaceDisplay::notify_swap_done_gated(unsigned id, ::SwapInfoBlob *, unsigned *, unsigned)
{
    auto *req = at<IOMFBSwapIORequest *>(this, kCurrentSwap);
    if (!req || at<uint32_t>(req, kSwapDrop)) return kIOReturnUnsupported;
    FrameInfo info = {id, {at<uint64_t>(this, kSwapInfoTime), 0,
                          at<uint64_t>(req, kSwapInfoA), at<uint32_t>(req, kSwapInfoB), 0}};
    if (at<uint16_t>(this, kSwapInfoHeld)) {
        const unsigned next = (swapInfoWrite + 1) % kSwapInfoRing;
        if (next != swapInfoRead) {
            swapInfo[swapInfoWrite] = info;
            swapInfoWrite = next;
        }
        return kIOReturnSuccess;
    }
    flushSwapInfo_gated();
    iomfbSwapInfoDispatch(this, &info);
    return kIOReturnSuccess;
}

void SurfaceDisplay::flushSwapInfo_gated()
{
    while (swapInfoRead != swapInfoWrite) {
        iomfbSwapInfoDispatch(this, &swapInfo[swapInfoRead]);
        swapInfoRead = (swapInfoRead + 1) % kSwapInfoRing;
    }
}

IOReturn SurfaceDisplay::do_swap_info_notify_gated(IOMFBNotifyRequest *req, const SwapInfoBlob *blob)
{
    if (!req || !blob) return kIOReturnBadArgument;
    auto *info = reinterpret_cast<const FrameInfo *>(blob);
    const uint32_t mask = at<uint32_t>(req, 120);
    io_user_reference_t args[12] = {mask, info->swapID};
    unsigned n = 2;
    for (unsigned i = 0; i < 5; ++i) {
        if (!(mask & (1u << i))) continue;
        uint64_t value = i == 1 ? info->words[0] - at<uint64_t>(req, 128) : info->words[i];
        if (mask >> 31) {
            args[n++] = (uint32_t)value;
            args[n++] = value >> 32;
        } else args[n++] = value;
    }
    at<uint64_t>(req, 128) = info->words[0];
    return userClientSendAsyncResult(&at<io_user_reference_t>(req, 24), kIOReturnSuccess,
                                     args, n, kIOUserNotifyOptionCanDrop);
}

extern "C" kern_return_t surface_display_start(kmod_info_t *, void *)
{
#ifdef SURFACE_M7
    if (!m7::makeBroker()) return KERN_FAILURE;
    sysctl_register_oid(&sysctl__debug_surface_still);
    sysctl_register_oid(&sysctl__debug_surface_follow);
    sysctl_register_oid(&sysctl__debug_surface_shift);
    sysctl_register_oid(&sysctl__debug_surface_sizes);
    sysctl_register_oid(&surface6::sysctl__debug_surface_panel_rest);
#endif
#ifdef SURFACE_SCREENS
    sysctl_register_oid(&sysctl__debug_surface_screen);
#endif
    return KERN_SUCCESS;
}
extern "C" kern_return_t surface_display_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
