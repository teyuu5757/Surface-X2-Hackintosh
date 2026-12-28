// SPDX-License-Identifier: BSD-2-Clause-Patent
// Surface Darwin. Adapted from tools/stage1-kc/native-display/X1EGopDisplay.cpp
// (xnulinux XnuDisplay and Droid-VM/macOS-DroidVM, BSD-2-Clause-Patent).
// Single linear BGRA scanout. Only the M6 profile adds a gated panel service.
#include "../stage1-kc/native-display/IOMobileFramebufferABI.h"
#include "../surface-m2/SurfaceWindow.h"
#include "SurfaceScanout.h"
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
#ifdef M6_TABLET
#include "../surface-m6/PanelDriver.h"
#ifdef SURFACE_M7
#include "../surface-m6/Journal.h"
#include "../surface-m7/GpuDriver.h"
#include "../surface-m7/DisplayBoard.h"
#endif
#endif

#if M5_PORT != 2 && M5_PORT != 3
#error "GOP display requires the virtual or measured Surface storage boot"
#endif

// The 26C60 display layout is the one used by X1EGopDisplay.cpp.
// Preserve the earlier ABI for the existing 26B123 diagnostic guest.
static constexpr uint32_t kColorID = 100, kTimingID = 1000;
static constexpr uint32_t kHz = 60;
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


class AppleParavirtGPU : public IOService {
    OSDeclareDefaultStructors(AppleParavirtGPU)
public:
    bool start(IOService *provider) override
    {
        if (!provider->getProperty("surface-gop") || !IOService::start(provider)) return false;
        setProperty("DisplayPortCount", 1ULL, 32);
        registerService();
        IOLog("Surface M5 GOP provider online\n");
        return true;
    }
};
OSDefineMetaClassAndStructors(AppleParavirtGPU, IOService)

struct FrameInfo {
    uint32_t swapID;
    uint64_t words[5];
};
static_assert(sizeof(FrameInfo) == 48, "IOMFB frame notification");

class SurfaceDisplay : public IOMobileFramebufferLegacy {
    OSDeclareDefaultStructors(SurfaceDisplay)
    PE_Video video = {};
    IOMemoryMap *mapping = nullptr;
    IOTimerEventSource *timer = nullptr;
#ifdef SURFACE_M7
    IOTimerEventSource *flipTimer = nullptr;
    static void turn(OSObject *, IOTimerEventSource *);
    void orderFrame(IOSurface *);
#endif
    bool pumping = false;
    bool displayOn = false;
    bool submitted = false;
    bool skipped = false;
    bool waitReleased = false;
    uint32_t seenLayerMasks = 0;
    unsigned frames = 0, ticks = 0;
#ifdef SURFACE_M7
    static void gpuWorker(void *, wait_result_t);
    void stop(IOService *) override;
    m7::Broker transfers{};
    m7::ScanBoard engine{};
    IOReturn callPlatformFunction(const OSSymbol *name,bool wait,void *task,void *security,
                                  void *props,void *client) override;
    uint64_t copyTime = 0;
    unsigned slowCopies = 0, peakCopy = 0;
#endif
    DisplayColorRemapMode colorRemap = static_cast<DisplayColorRemapMode>(0);
    static constexpr unsigned kSwapInfoRing = 6;
    FrameInfo swapInfo[kSwapInfoRing] = {};
    unsigned swapInfoRead = 0, swapInfoWrite = 0;

#ifdef M6_TABLET
    bool panelVerified = false;
    bool panelChecked = false;
    unsigned lastEdge = 0;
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
    IOReturn get_timing_attributes_gated(IOMFB::RefreshTimingAttributes *, bool) const override;
    IOReturn set_digital_out_mode(unsigned, unsigned) override;
    IOReturn get_dot_pitch(unsigned *pitch) override
    {
        if (!pitch) return kIOReturnBadArgument;
        *pitch = M5_PORT == 2 ? 96 : 267;
        return kIOReturnSuccess;
    }
    IOReturn set_display_device(unsigned) override { return kIOReturnSuccess; }
    IOReturn verify_swap(IOMFBSwapIORequest *req) override
    {
        if (!req) return 0;
        if (!submitted) {
            submitted = true;
            IOLog("Surface M5 GOP first swap submitted\n");
        }
        return 1;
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
    IOReturn swap_set_color_matrix(IOMFBColorFixedMatrix *, IOMFBColorMatrixFunction, unsigned) override
    {
        return kIOReturnSuccess;
    }
    // Upstream XnuDisplay's cursor-position and visibility parameter.
    IOReturn set_parameter(IOMFBParameterName name, const unsigned long long *values, unsigned count) override
    {
        if (static_cast<uint32_t>(name) != UINT32_MAX)
            return IOMobileFramebufferLegacy::set_parameter(name, values, count);
        if (!values || count != 4) return kIOReturnBadArgument;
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
OSDefineDefaultStructors(SurfaceDisplay, IOMobileFramebufferLegacy)

bool SurfaceDisplay::publishMode()
{
    const uint32_t w = video.v_width, h = video.v_height;
    const uint32_t dpi = M5_PORT == 2 ? 96 : 267;
    const uint32_t displaySerial = (w << 16) | h;
    // Fixed timing. Pixel clock, active area and porches describe
    // a single mode, without changing the firmware scanout.
    const uint32_t timingData[20] = {
        0, w + 160, w, 32, 80, 48, 0, 1,
        0, h + 23, h, 6, 14, 3, kHz << 16, 0,
        0, (w + 160) * (h + 23) * kHz, 0, 0
    };
    auto *timing = ioavTimingWithData(timingData, 2, 4);
    auto *color = ioavColorWithCapabilities(2, 8, 0, 0, 0, 16, false, nullptr, nullptr, nullptr, nullptr);
    auto *colors = OSArray::withCapacity(1);
    auto *timingColors = OSArray::withCapacity(1);
    auto *modes = OSArray::withCapacity(1);
    auto *attrs = OSDictionary::withCapacity(16);
    auto *product = OSDictionary::withCapacity(8);
    auto *transport = OSDictionary::withCapacity(2);
    auto *limits = OSDictionary::withCapacity(5);
    auto *scaling = OSDictionary::withCapacity(2);
    auto *rgb = OSDictionary::withCapacity(3);
    auto *white = point(20493, 21561);
    auto *prefs = OSDictionary::withCapacity(1);
    bool ok = false;
    do {
        if (!timing || !color || !colors || !timingColors || !modes || !attrs || !product || !transport ||
            !limits || !scaling || !rgb || !white || !prefs) break;
        at<uint64_t>(timing, 16) = kTimingID;
        at<uint32_t>(timing, 24) = 2000;
        at<uint64_t>(color, 16) = kColorID;
        at<uint32_t>(color, 24) = kColorID;
        if (!colors->setObject(color) || !timingColors->setObject(color) || !modes->setObject(timing)) break;
        ioavTimingSetColorElements(timing, timingColors);
        // Upstream XnuDisplay's single GOP mode, with this panel's size.
        if (!(appendDictionary(rgb, "Red", point(41943, 21627)) &&
              appendDictionary(rgb, "Green", point(19661, 39322)) &&
              appendDictionary(rgb, "Blue", point(9830, 3932)) &&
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
    } while (false);
    OSSafeReleaseNULL(timing);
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
    return ok && set_digital_out_mode(kColorID, kTimingID) == kIOReturnSuccess &&
           iomfbSetDisplayRefreshProperties(this);
}

IOReturn SurfaceDisplay::set_digital_out_mode(unsigned color, unsigned timing)
{
    if (color != kColorID || timing != kTimingID) return kIOReturnBadArgument;
    at<uint32_t>(this, kDisplayWidth) = video.v_width;
    at<uint32_t>(this, kDisplayHeight) = video.v_height;
    setProperty("DisplayWidth", video.v_width, 32);
    setProperty("DisplayHeight", video.v_height, 32);
    setProperty("DPTimingModeId", timing, 32);
    return kIOReturnSuccess;
}

IOReturn SurfaceDisplay::get_timing_attributes_gated(IOMFB::RefreshTimingAttributes *attrs, bool) const
{
    if (!attrs) return 0;
    auto *values = reinterpret_cast<uint64_t *>(attrs);
    uint64_t period;
    nanoseconds_to_absolutetime(1000000000ULL / kHz, &period);
    values[0] = values[2] = (1ULL << 32) / kHz;
    values[1] = values[3] = period;
    values[4] = values[5] = 0;
    return 1;
}

#ifdef SURFACE_M7
IOReturn SurfaceDisplay::callPlatformFunction(const OSSymbol *name,bool wait,void *task,
                                              void *security,void *props,void *client)
{
    if (!name || !name->isEqualTo("SurfaceMetalBrokerRC27"))
        return IOMobileFramebufferLegacy::callPlatformFunction(name,wait,task,security,props,client);
    // The display owns the worker and buffers. The accelerator owns its
    // IOUserClient. Only this in-kernel call returns a broker reference.
    if (!task || !client || security || props || isInactive()) return kIOReturnNotReady;
    *static_cast<m7::Broker **>(client)=&transfers;
    return kIOReturnSuccess;
}
void SurfaceDisplay::gpuWorker(void *arg, wait_result_t)
{
    auto *self=static_cast<SurfaceDisplay *>(arg);
    auto &b=self->transfers;
    while (!self->isInactive()) {
        auto *gpu=IONewZero(m7::Device,1);
        if (!gpu) break;
        unsigned board=0;
        gpu->display=PE_parse_boot_argn("m6-board",&board,sizeof(board)) && M6Has(board,M6_DISPLAY);
        gpu->layer=self->scan.layer;
        gpu->broker=&self->transfers;
        gpu->start();
        bool clean=gpu->cleanStop;
        IODelete(gpu,m7::Device,1);
        if (!clean || m7::Broker::read(b.state)!=m7::Broker::Closed) break;
        // A periodic clock redraw alone cannot keep GX powered. Wake for
        // repeated activity, never after an uncertain drain or MMU restore.
        unsigned base=m7::Broker::read(b.demand);
        for (unsigned i=0;!self->isInactive() && !m7::Broker::read(b.terminating);i++) {
            IOSleep(100);
            unsigned current=m7::Broker::read(b.demand);
            // Only rearm a cleanly exhausted or suspended service on
            // genuine display demand. Never schedule a synthetic wake.
            if (!m7::Broker::read(b.suspended) && current-base>=2) break;
            if (i%5==4 || m7::Broker::read(b.suspended)) base=current;
        }
        if (self->isInactive() || m7::Broker::read(b.terminating) || !b.rearm()) break;
    }
    self->release();
    thread_terminate(current_thread());
}

void SurfaceDisplay::stop(IOService *provider)
{
    m7::Broker::store(transfers.terminating,1);
    scan.leaveHardware();
    transfers.powered(false,false,true);
    m7::Broker::store(transfers.suspended,1);
    IOMobileFramebufferLegacy::stop(provider);
}
#endif

bool SurfaceDisplay::start(IOService *provider)
{
    if (getPlatform()->getConsoleInfo(&video) != kIOReturnSuccess) return false;
    const uint64_t base = video.v_baseAddr & ~3ULL;
    const uint64_t w = video.v_width, h = video.v_height, stride = video.v_rowBytes;
    IOLog("Surface M5 GOP console %lux%lu depth=%lu stride=%lu\n",
          video.v_width, video.v_height, video.v_depth, video.v_rowBytes);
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
    // Recheck the exact console descriptor, including every physical span.
    // Never derive a DMA destination from a swap, a client or a boot argument.
    if (w==m7::panelWidth && h==m7::panelHeight && stride==m7::packedRow &&
        base>=0x40000000 && base<=(1ull<<36)-m7::panelBytes &&
        memory->getLength()==m7::panelBytes) {
        unsigned offset=0;
        while (offset<m7::panelBytes) {
            IOByteCount length=0;
            if (memory->getPhysicalSegment(offset,&length,kIOMemoryMapperNone)!=base+offset ||
                !length || length>m7::panelBytes-offset || (length&4095)) break;
            offset+=unsigned(length);
        }
        if (offset==m7::panelBytes) transfers.console=base;
    }
#endif
    mapping = memory->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapWriteCombineCache);
    memory->release();
    if (!mapping || !mapping->getVirtualAddress() || mapping->getLength() < stride * h) return false;
    scan.width = w;
    scan.height = h;
    scan.row = stride;
    scan.output = reinterpret_cast<uint8_t *>(mapping->getVirtualAddress());
#ifdef SURFACE_M7
    // Bare GOP has a single scanout. Keep the r8 WindowServer contract
    // and its lazy CPU allocations even if the GPU worker never starts.
    transfers.trace.data=IONewZero(m7::PresentationLog::Data,1);
    if (transfers.trace.data) transfers.trace.data->stalls=IONewZero(m7::Stalls,1);
    if (transfers.trace.data) transfers.trace.data->pointer.pace=IONewZero(m7::PointerPace,1);
    transfers.trace.stamp=[]() -> unsigned {
        uint64_t t,ns;
        clock_get_uptime(&t);
        absolutetime_to_nanoseconds(t,&ns);
        return unsigned(ns/1000);
    };
    transfers.rest=[](unsigned us) {
        if (us<1000) IODelay(us);
        else IOSleep(us/1000);
    };
    scan.broker=&transfers;
    scan.follow();
    // rc18: before the family starts, which may send the first power notice
    // at once. rc17 learnt of the native route only after that.
    unsigned route=0;
    if (PE_parse_boot_argn("m7-native",&route,sizeof(route)) && (route==1 || route==2)) transfers.route();
    if (transfers.console) engine.connect(transfers);
    scan.layer=static_cast<m7::CursorLayer *>(IOMallocZero(sizeof(m7::CursorLayer)));
#endif
    if (!IOMobileFramebufferLegacy::start(provider)) {
        IOLog("Surface M5 GOP family failed to start\n");
        return false;
    }
#ifdef SURFACE_M7
    thread_t worker;
    retain();
    if (kernel_thread_start(gpuWorker,this,&worker)==KERN_SUCCESS) thread_deallocate(worker);
    else {
        release();
        IOLog("Surface M7 GPU worker unavailable, CPU desktop retained\n");
    }
#endif
    IOLog("Surface M5 GOP online %ux%u at %u Hz\n", display_width(), display_height(), kHz);
    return true;
}

#ifdef M6_TABLET
IOReturn SurfaceDisplay::set_brightness_gated(int value)
{
    auto *b = __atomic_load_n(&surface6::oled.control, __ATOMIC_ACQUIRE);
    if (!b) return kIOReturnUnsupported;
    if (value <= 0) return kIOReturnBadArgument;
    return b->requestNits(unsigned(value), X1EBacklight::kSourceIOMFB);
}

IOReturn SurfaceDisplay::swap_submit(IOMFBSwapRec *rec, IOUserClient *client, unsigned *out)
{
    // 26C60 swap record offsets from the upstream IOMFB adapter.
    const uint8_t *r = reinterpret_cast<const uint8_t *>(rec);
    uint64_t bits = 0, q16 = 0;
    if (r && __atomic_load_n(&surface6::oled.control, __ATOMIC_ACQUIRE) &&
        r[x1e_bl::kSwapBrightnessPresent + 96]) {
        __builtin_memcpy(&bits, r + x1e_bl::kSwapBrightnessNits + 96, sizeof(bits));
        if (x1e_bl::doubleBitsToQ16(bits, uint64_t(x1e_bl::kMaxNitsDefault) << 16, &q16))
            q16 = 0;
    }
    IOReturn result = IOMobileFramebufferLegacy::swap_submit(rec, client, out);
    if (result == kIOReturnSuccess && q16)
        __atomic_store_n(&surface6::oled.pending, q16, __ATOMIC_RELEASE);
    return result;
}
#endif

void SurfaceDisplay::free()
{
#ifdef M6_TABLET
    auto *b = __atomic_exchange_n(&surface6::oled.control, (X1EBacklight *)nullptr, __ATOMIC_ACQ_REL);
    if (b) { b->stop(this); b->detach(this); b->release(); }
    surface6::oled.close();
#endif
#ifdef SURFACE_M7
    OSSafeReleaseNULL(flipTimer);
    engine.close();
    if (transfers.trace.data && transfers.trace.data->stalls) IODelete(transfers.trace.data->stalls,m7::Stalls,1);
    if (transfers.trace.data && transfers.trace.data->pointer.pace) IODelete(transfers.trace.data->pointer.pace,m7::PointerPace,1);
    if (transfers.trace.data) IODelete(transfers.trace.data,m7::PresentationLog::Data,1);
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
    // AUX probing is bounded, reads capabilities only and never changes a level.
    auto &panel = surface6::oled;
    if (!panelChecked) {
        unsigned board = 0;
        panelChecked = true;
        if (PE_parse_boot_argn("m6-board", &board, sizeof(board)) && M6Has(board, M6_DISPLAY))
            panelVerified = panel.probe();
        if (!panelVerified) panel.close();
        panel.snapshot();
    }
#endif
    if (!publishMode()) {
        IOLog("Surface M5 GOP cannot publish timing\n");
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
    if (!flipTimer) __atomic_store_n(&flipTimer, IOTimerEventSource::timerEventSource(this, turn), __ATOMIC_RELEASE);
    if (flipTimer && getWorkLoop()->addEventSource(flipTimer) != kIOReturnSuccess)
        IOLog("Surface M7 flips wait for the refresh\n");
#endif
    at<uint8_t>(this, kHardwareStarted) = 1;
    PMinit();
    getPlatform()->PMRegisterDevice(getProvider(), this);
    registerPowerDriver(this, powerStates, 2);
    hotPlug_notify(1);
#ifdef M6_TABLET
    if (panelVerified && !__atomic_load_n(&panel.control, __ATOMIC_ACQUIRE)) {
        if (auto *b = X1EBacklight::create(this)) {
            panel.panel.stage = surface6::Published;
            __atomic_store_n(&panel.control, b, __ATOMIC_RELEASE);
        }
        panel.snapshot();
    }
#endif
    timer->enable();
#ifdef SURFACE_M7
    if (flipTimer) flipTimer->enable();
#endif
    timer->setTimeoutUS(1000000 / kHz);
    return true;
}

IOReturn SurfaceDisplay::stop_hardware_gated()
{
#ifdef SURFACE_M7
    scan.leaveHardware();
    // rc17: on the native route the GPU service outlives a display that its
    // client has put out; only system sleep suspends it (MetalBridge.h).
    transfers.powered(at<uint32_t>(this, kSystemPower) != 0, at<uint32_t>(this, kClientPower) != 0, true);
#endif
#ifdef SURFACE_M7
    if (flipTimer) {
        flipTimer->cancelTimeout();
        flipTimer->disable();
        getWorkLoop()->removeEventSource(flipTimer);
    }
#endif
    if (timer) {
        timer->cancelTimeout();
        timer->disable();
        getWorkLoop()->removeEventSource(timer);
        OSSafeReleaseNULL(timer);
    }
    at<uint8_t>(this, kHardwareStarted) = 0;
    return kIOReturnSuccess;
}

IOReturn SurfaceDisplay::do_power_state_change_gated()
{
    const bool enabled = at<uint32_t>(this, kSystemPower) && at<uint32_t>(this, kClientPower);
#ifdef SURFACE_M7
    if (!enabled) scan.leaveHardware();
    transfers.powered(at<uint32_t>(this, kSystemPower) != 0, at<uint32_t>(this, kClientPower) != 0);
#endif
    if (enabled != displayOn) {
        displayOn = enabled;
        at<uint32_t>(this, kPowered) = enabled;
        IOLog("Surface M5 GOP display %s\n", enabled ? "on" : "off");
        powerstate_notify(true, enabled);
    }
    return kIOReturnSuccess;
}

void SurfaceDisplay::refresh(OSObject *owner, IOTimerEventSource *source)
{
    auto *self = static_cast<SurfaceDisplay *>(owner);
    if (!source || source != self->timer) return;
    unsigned next = 1000000 / kHz, period = 1000000000 / kHz;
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
        unsigned state=layer->get();
        if (state==m7::CursorLayer::Wanted) layer->capture(self->scan);
        else if (state==m7::CursorLayer::Rendered && layer->present(self->scan))
            __asm__ volatile("dsb oshst" ::: "memory");
    }
#endif
    if (self->ticks % 12 == 0 && self->scan.ready && !self->pumping) {
        auto *r = IOService::getResourceService();
        OSObject *obj = r ? r->copyProperty("SurfaceRotationRequest") : nullptr;
        auto *number = OSDynamicCast(OSNumber, obj);
        if (number && number->unsigned32BitValue() != self->scan.turns &&
            self->scan.rotate(number->unsigned32BitValue()))
            r->setProperty("SurfaceRotationApplied", self->scan.turns, 32);
        OSSafeReleaseNULL(obj);
    }
    if (auto *b = __atomic_load_n(&surface6::oled.control, __ATOMIC_ACQUIRE)) {
        uint64_t request = __atomic_exchange_n(&surface6::oled.pending, 0, __ATOMIC_ACQ_REL);
        if (request) b->requestNits(request, X1EBacklight::kSourceSwap);
        if (auto *r = IOService::getResourceService()) {
            if (!(self->ticks % 6)) {
                OSObject *v = r->copyProperty("SurfaceEdgeLevel");
                auto *n = OSDynamicCast(OSNumber, v);
                const unsigned pct = n ? n->unsigned32BitValue() : 0;
                if (pct >= 15 && pct <= 90 && pct != self->lastEdge) {
                    const uint64_t q = (uint64_t(pct) * x1e_bl::kMaxNitsDefault << 16) / 100;
                    if (b->requestNits(q, X1EBacklight::kSourceNits) == kIOReturnSuccess)
                        self->lastEdge = pct;
                }
                OSSafeReleaseNULL(v);
            }
            if (!(self->ticks % kHz)) {
                OSObject *diag = b->copyProperty("X1EBacklightDiag");
                if (diag) r->setProperty("SurfacePanelRequests", diag);
                OSSafeReleaseNULL(diag);
            }
        }
    }
#endif
#ifdef SURFACE_M7
    if (self->transfers.nativePending() || (self->scan.ready && self->scan.pointerWaits())) turn(self, self->flipTimer);
#endif
    iomfbNoteVBL(self, period);
    if (!at<uint16_t>(self, kSwapInfoHeld)) self->flushSwapInfo_gated();
    self->swap_begin_gated();
    if (++self->ticks == kHz) {
        IOLog("Surface M5 GOP vbl=%u registered=%u frames=%u\n", self->ticks,
              (unsigned)!!(self->getState() & kIOServiceRegisteredState), self->frames);
    }
#ifdef SURFACE_M7
    // rc26: the next tick at the end of the panel's visible lines, as XnuDisplay::dpuNextVBL
    // (sqlsec eaa3489) has it. Without the display engine the timer runs by itself as before.
    if (link && self->displayOn && link->tick) {
        if (const unsigned left = link->tick(self->transfers.dpu.board)) next = left;
    }
    if (pace) pace->tickAt = self->transfers.trace.stamp() + next;
#endif
    if (source == self->timer) source->setTimeoutUS(next);
}

#ifdef SURFACE_M7
// rc22. A frame of the native route is copied by the GPU behind its rendering.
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

// Before a frame of the native route is copied. The front end may hand over a
// surface as soon as its commands are submitted where the surface says that
// the display waits by itself ("XnuDisplayFence", as upstream's display sets it
// on each surface swapped); here the order of the ring is that wait. It holds
// once the commands have reached the kernel. Where that is not sure, the front
// end's own word ("XnuDisplayPending") is waited for, at most 100 ms.
void SurfaceDisplay::orderFrame(IOSurface *surface)
{
    auto *d = transfers.trace.data;
    if (!d || !m7::Broker::read(d->nativeDesktop)) return;
    uint32_t unused = 0;
    if (transfers.nativeReady()) {
        OSObject *value = ioSurfaceCopyValue(surface, "XnuDisplayFence", &unused);
        if (value != kOSBooleanTrue) ioSurfaceSetValue(surface, "XnuDisplayFence", kOSBooleanTrue, &unused);
        OSSafeReleaseNULL(value);
    }
    transfers.orderNative([](void *p) {
        uint32_t none = 0;
        OSObject *value = ioSurfaceCopyValue(static_cast<IOSurface *>(p), "XnuDisplayPending", &none);
        const bool pending = value == kOSBooleanTrue;
        OSSafeReleaseNULL(value);
        return pending;
    }, surface);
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
        map = memory->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapReadOnly);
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
        if (w==m7::panelWidth && h==m7::panelHeight && stride==m7::packedRow) {
            auto &s=pixels.source;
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

bool SurfaceDisplay::blit(IOMFBSwapIORequest *request)
{
    const uint8_t layers = at<uint8_t>(request, kSwapLayers);
    // As in the upstream GOP driver, record each new layer combination.
    const uint32_t mask = 1u << (layers & 15u);
    if (!(seenLayerMasks & mask)) {
        seenLayerMasks |= mask;
        IOLog("Surface M5 GOP swap layers %#x:", layers);
        for (unsigned layer = 0; layer < kSwapLayerCount; ++layer) {
            auto *image = (layers & (1u << layer)) ?
                at<IOSurface *>(request, kMainSurface + layer * sizeof(IOSurface *)) : nullptr;
            if (image) {
                IOLog(" %u: %llux%llu %#x", layer, ioSurfaceWidth(image),
                      ioSurfaceHeight(image), ioSurfacePixelFormat(image));
                if (ioSurfacePixelFormat(image) == kFormatLosslessBGRA && ioSurfacePlaneCount(image))
                    IOLog(" plane 0 offset %llu row %llu element %llu", ioSurfacePlaneOffset(image, 0),
                          ioSurfacePlaneBytesPerRow(image, 0), ioSurfacePlaneBytesPerElement(image, 0));
            }
        }
        IOLog("\n");
    }
    SurfaceLayer main, cursor;
    int32_t x = 0, y = 0;
    // The upstream driver selects the desktop by surface size. With the
    // GOP's 1:1 scaling limits the main surface must match the scanout.
    IOSurface *desktop = nullptr;
    for (unsigned layer = 0; layer < kSwapLayerCount; ++layer) {
        if (layer == 1 || !(layers & (1u << layer))) continue;
        auto *image = at<IOSurface *>(request, kMainSurface + layer * sizeof(IOSurface *));
        if (image && ioSurfaceWidth(image) == scan.width && ioSurfaceHeight(image) == scan.height &&
            (ioSurfacePixelFormat(image) == kFormatBGRA || ioSurfacePixelFormat(image) == kFormatLosslessBGRA)) {
            desktop = image;
            break;
        }
    }
#ifdef SURFACE_M7
    bool mainReady = desktop && main.open(desktop, scan.width, scan.height, transfers.nativeReady() && !scan.turns);
#else
    const bool mainReady = desktop && main.open(desktop, scan.width, scan.height);
#endif
    bool cursorReady = false;
    if (layers & 2u) {
        auto *image = at<IOSurface *>(request, kMainSurface + 8);
        cursorReady = !image || cursor.open(image, scan.cursorMax, scan.cursorMax);
#ifdef SURFACE_M7
        if (scan.layer) scan.layer->recordSwap(image!=nullptr,cursorReady);
#endif
        // Cursor coordinates are unaligned in the pinned swap layout.
        const auto *p = reinterpret_cast<const uint8_t *>(request);
        memcpy(&x, p + 97, sizeof(x));
        memcpy(&y, p + 101, sizeof(y));
    }
    if (!mainReady && !cursorReady) return false;
    if (!scan.desktop) scan.desktop = static_cast<uint8_t *>(IOMalloc(scan.width * scan.height * 4));
    if (!scan.cursor) scan.cursor = static_cast<uint8_t *>(IOMalloc(scan.cursorBytes));
    if (!scan.desktop || !scan.cursor) return false;
    // Match the upstream GOP handoff when WindowServer supplies its first
    // desktop frame. Avoid painting kernel console text over the scanout.
    if (mainReady && !frames) {
        IOLog("Surface M5 GOP presenting main %ux%u\n", scan.width, scan.height);
        PE_initialize_console(nullptr, kPEDisableScreen);
    }
#ifdef SURFACE_M7
    uint64_t before = 0;
    if (mainReady) clock_get_uptime(&before);
    if (scan.layer && scan.layer->advertised) scan.layer->applyMotion(scan);
#endif
#ifdef SURFACE_M7
    transfers.surfaceID=mainReady ? ioSurfaceID(desktop):0;
    bool queued = false;
    if (mainReady) {
        orderFrame(desktop);
        if (!main.pixels.bytes) {
            queued = scan.presentQueued(main.pixels, cursorReady ? &cursor.pixels : nullptr);
            // Not this time: the CPU's view, and the way of every other frame.
            if (!queued && !main.reach()) mainReady = false;
        }
        if (!queued) transfers.finishNative();
        else if (flipTimer) flipTimer->setTimeoutUS(400);
    }
    scan.present(mainReady ? &main.pixels : nullptr, cursorReady ? &cursor.pixels : nullptr, x, y, queued);
    if (!queued && flipTimer && scan.pointerWaits()) flipTimer->setTimeoutUS(100);
#else
    scan.present(mainReady ? &main.pixels : nullptr, cursorReady ? &cursor.pixels : nullptr, x, y);
#endif
    __asm__ volatile("dsb oshst" ::: "memory");
#ifdef SURFACE_M7
    if (mainReady) {
        if (scan.layer) m7::CursorLayer::count(scan.layer->frames);
        uint64_t now, ns;
        clock_get_uptime(&now);
        absolutetime_to_nanoseconds(now-before, &ns);
        unsigned us = unsigned(ns/1000);
        copyTime += us;
        slowCopies += us >= 16667;
        if (us>peakCopy) peakCopy=us;
        if (frames<2 || (frames&31)==0) {
            if (auto *r = IOService::getResourceService()) {
                r->setProperty("SurfaceM7MeanUS",copyTime/(frames+1),64);
                r->setProperty("SurfaceM7MaxUS",peakCopy,32);
                r->setProperty("SurfaceM7Slow",slowCopies,32);
                r->setProperty("SurfaceM7Frames",frames+1,32);
            }
        }
    }
#endif
    if (mainReady && ++frames == 1) IOLog("Surface M5 GOP first BGRA frame\n");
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
            if (!blit(request) && !skipped) {
                skipped = true;
                IOLog("Surface M5 GOP swap without displayable surfaces\n");
            }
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
        if (!waitReleased) {
            waitReleased = true;
            IOLog("Surface M5 GOP completed swap available for reuse\n");
        }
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
    IOLog("Surface M5 GOP driver loaded\n");
    return KERN_SUCCESS;
}
extern "C" kern_return_t surface_display_stop(kmod_info_t *, void *) { return KERN_FAILURE; }
