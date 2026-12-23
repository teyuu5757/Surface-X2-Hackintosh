// SPDX-License-Identifier: BSD-2-Clause-Patent
// Surface Darwin. Adapted from tools/stage1-kc/native-display/X1EGopDisplay.cpp
// (xnulinux XnuDisplay and Droid-VM/macOS-DroidVM, BSD-2-Clause-Patent).
// Single linear BGRA scanout. No Qualcomm DPU, panel or power MMIO.
#include "../stage1-kc/native-display/IOMobileFramebufferABI.h"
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

#if M5_PORT != 2
#error "The display is only linked into the virtual APFS guest"
#endif

// The layout below is for the pinned 26B123 driver set, independent of
// the version of the guest's filesystem. See IOMobileFramebufferABI.h.
static constexpr uint32_t kColorID = 100, kTimingID = 1000;
static constexpr uint32_t kHz = 60;
static constexpr size_t kHardwareStarted = 140;
static constexpr size_t kDisplayWidth = 7152, kDisplayHeight = 7156;
static constexpr size_t kSystemPower = 7180, kClientPower = 7184, kPowered = 7188;
static constexpr size_t kCurrentSwap = 6720, kQueueFirst = 6728, kQueueLast = 6736;
static constexpr size_t kSwapLayers = 984, kSwapDrop = 1004, kMainSurface = 2944;
static constexpr size_t kNext = 3384, kPrevious = 3392;
static_assert(kIomfbLegacySize == 0x1de0, "26B123 display ABI required");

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
uint64_t ioSurfaceWidth(const IOSurface *) __asm("__ZNK9IOSurface8getWidthEv");
uint64_t ioSurfaceHeight(const IOSurface *) __asm("__ZNK9IOSurface9getHeightEv");
uint64_t ioSurfaceBytesPerRow(const IOSurface *) __asm("__ZNK9IOSurface14getBytesPerRowEv");
uint64_t ioSurfaceBaseOffset(const IOSurface *) __asm("__ZNK9IOSurface13getBaseOffsetEv");
uint32_t ioSurfacePixelFormat(const IOSurface *) __asm("__ZNK9IOSurface14getPixelFormatEv");
IOMemoryDescriptor *ioSurfaceMemory(const IOSurface *) __asm("__ZNK9IOSurface19getMemoryDescriptorEv");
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

class SurfaceDisplay : public IOMobileFramebufferLegacy {
    OSDeclareDefaultStructors(SurfaceDisplay)
    PE_Video video = {};
    IOMemoryMap *mapping = nullptr;
    IOTimerEventSource *timer = nullptr;
    bool pumping = false;
    unsigned frames = 0, ticks = 0;

    bool publishMode();
    SurfaceScanout scan = {};
    bool blit(IOMFBSwapIORequest *);
    static void refresh(OSObject *, IOTimerEventSource *);
public:
    bool start(IOService *) override;
    void free() override;
    bool start_hardware() override;
    IOReturn stop_hardware_gated() override;
    IOReturn swap_begin_gated() override;
    IOReturn do_power_state_change_gated() override;
    IOReturn get_timing_attributes_gated(IOMFB::RefreshTimingAttributes *, bool) const override;
    IOReturn set_digital_out_mode(unsigned, unsigned) override;
    IOReturn get_dot_pitch(unsigned *pitch) override
    {
        if (!pitch) return kIOReturnBadArgument;
        *pitch = 96; // virtual screen
        return kIOReturnSuccess;
    }
    IOReturn set_display_device(unsigned) override { return kIOReturnSuccess; }
    IOReturn verify_swap(IOMFBSwapIORequest *req) override { return req != nullptr; }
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
    IOReturn notify_crc_ready_gated(unsigned) override { return kIOReturnUnsupported; }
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
    // Fixed virtual timing. Pixel clock, active area and porches describe
    // a single mode, without changing the firmware scanout.
    const uint32_t timingData[20] = {
        0, w + 160, w, 32, 80, 48, 0, 1,
        0, h + 23, h, 6, 14, 3, kHz << 16, 0,
        0, (w + 160) * (h + 23) * kHz, 0, 0
    };
    auto *timing = ioavTimingWithData(timingData, 2, 4);
    auto *color = ioavColorWithCapabilities(2, 8, 0, 0, 0, 16, false, nullptr, nullptr, nullptr, nullptr);
    auto *colors = OSArray::withCapacity(1);
    auto *modes = OSArray::withCapacity(1);
    auto *attrs = OSDictionary::withCapacity(12);
    auto *product = OSDictionary::withCapacity(4);
    auto *transport = OSDictionary::withCapacity(2);
    auto *limits = OSDictionary::withCapacity(5);
    auto *rgb = OSDictionary::withCapacity(3);
    auto *prefs = OSDictionary::withCapacity(1);
    bool ok = false;
    do {
        if (!timing || !color || !colors || !modes || !attrs || !product || !transport ||
            !limits || !rgb || !prefs) break;
        at<uint64_t>(timing, 16) = kTimingID;
        at<uint32_t>(timing, 24) = 2000;
        at<uint64_t>(color, 16) = kColorID;
        at<uint32_t>(color, 24) = kColorID;
        if (!colors->setObject(color) || !modes->setObject(timing)) break;
        ioavTimingSetColorElements(timing, colors);
        // Standard sRGB primaries and D65, in 16.16 fixed point.
        if (!(appendDictionary(rgb, "Red", point(41943, 21627)) &&
              appendDictionary(rgb, "Green", point(19661, 39322)) &&
              appendDictionary(rgb, "Blue", point(9830, 3932)) &&
              appendDictionary(attrs, "DefaultWhitePoint", point(20493, 21561)) &&
              attrs->setObject("Chromaticity", rgb) &&
              attrs->setObject("DefaultColorSpaceIsSRGB", kOSBooleanTrue) &&
              appendString(product, "ManufacturerID", "SFD") &&
              appendNumber(product, "ProductID", 1) &&
              appendString(product, "ProductName", "Surface Darwin Virtual Display") &&
              attrs->setObject("ProductAttributes", product) &&
              appendNumber(attrs, "NativeFormatHorizontalPixels", w) &&
              appendNumber(attrs, "NativeFormatVerticalPixels", h) &&
              appendNumber(attrs, "MaxHorizontalImageSize", (w * 254 + 4800) / 9600) &&
              appendNumber(attrs, "MaxVerticalImageSize", (h * 254 + 4800) / 9600) &&
              appendNumber(attrs, "PreciseAspectRatio", (w << 16) / h) &&
              appendString(transport, "Upstream", "Other") &&
              appendString(transport, "Downstream", "Other") &&
              appendNumber(limits, "MaxSrcBufferWidth", w) &&
              appendNumber(limits, "MaxSrcBufferHeight", h) &&
              appendNumber(limits, "MaxSrcRectWidth", w) &&
              appendNumber(limits, "MaxSrcRectHeight", h) &&
              appendNumber(limits, "IOMFBMaxCompressedSizeInBytes", 0))) break;
        ok = setProperty("DisplayAttributes", attrs) && setProperty("Transport", transport) &&
             setProperty("ColorElements", colors) && setProperty("TimingElements", modes) &&
             setProperty("IOMFBMaxSrcPixels", limits) && setProperty("ParavirtDisplayPrefs", prefs) &&
             setProperty("IOMFBSupportsICC", kOSBooleanFalse) && setProperty("external", true) &&
             setProperty("primary", 0ULL, 32);
    } while (false);
    OSSafeReleaseNULL(timing);
    OSSafeReleaseNULL(color);
    OSSafeReleaseNULL(colors);
    OSSafeReleaseNULL(modes);
    OSSafeReleaseNULL(attrs);
    OSSafeReleaseNULL(product);
    OSSafeReleaseNULL(transport);
    OSSafeReleaseNULL(limits);
    OSSafeReleaseNULL(rgb);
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

bool SurfaceDisplay::start(IOService *provider)
{
    if (getPlatform()->getConsoleInfo(&video) != kIOReturnSuccess) return false;
    const uint64_t base = video.v_baseAddr & ~3ULL;
    const uint64_t w = video.v_width, h = video.v_height, stride = video.v_rowBytes;
    IOLog("Surface M5 GOP console %lux%lu depth=%lu stride=%lu\n",
          video.v_width, video.v_height, video.v_depth, video.v_rowBytes);
    // QEMU virt RAM only. The boot loader already excludes console memory
    // from the XNU allocation. Never use a device-specific framebuffer PA.
    if (video.v_depth != 32 || !w || !h || w > 8192 || h > 4320 ||
        stride < 4 * w || (stride & 3) || stride > 65536 ||
        base < 0x40000000ULL || base > 0x440000000ULL - stride * h) return false;
    auto *memory = IOMemoryDescriptor::withPhysicalAddress(base, stride * h, kIODirectionOut);
    if (!memory) return false;
    mapping = memory->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapWriteCombineCache);
    memory->release();
    if (!mapping || !mapping->getVirtualAddress() || mapping->getLength() < stride * h) return false;
    scan.width = w;
    scan.height = h;
    scan.row = stride;
    scan.output = reinterpret_cast<uint8_t *>(mapping->getVirtualAddress());
    if (!IOMobileFramebufferLegacy::start(provider)) {
        IOLog("Surface M5 GOP family failed to start\n");
        return false;
    }
    IOLog("Surface M5 GOP online %ux%u at %u Hz\n", display_width(), display_height(), kHz);
    return true;
}

void SurfaceDisplay::free()
{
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
    if (!publishMode()) {
        IOLog("Surface M5 GOP cannot publish timing\n");
        return false;
    }
    timer = IOTimerEventSource::timerEventSource(this, refresh);
    if (!timer || getWorkLoop()->addEventSource(timer) != kIOReturnSuccess) {
        OSSafeReleaseNULL(timer);
        return false;
    }
    at<uint8_t>(this, kHardwareStarted) = 1;
    PMinit();
    getPlatform()->PMRegisterDevice(getProvider(), this);
    registerPowerDriver(this, powerStates, 2);
    hotPlug_notify(1);
    timer->enable();
    timer->setTimeoutUS(1000000 / kHz);
    return true;
}

IOReturn SurfaceDisplay::stop_hardware_gated()
{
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
    if (enabled != (at<uint32_t>(this, kPowered) != 0)) {
        at<uint32_t>(this, kPowered) = enabled;
        powerstate_notify(true, enabled);
    }
    return kIOReturnSuccess;
}

void SurfaceDisplay::refresh(OSObject *owner, IOTimerEventSource *source)
{
    auto *self = static_cast<SurfaceDisplay *>(owner);
    if (!source || source != self->timer) return;
    iomfbNoteVBL(self, 1000000000 / kHz);
    self->swap_begin_gated();
    if (++self->ticks == kHz) {
        IOLog("Surface M5 GOP vbl=%u registered=%u frames=%u\n", self->ticks,
              (unsigned)!!(self->getState() & kIOServiceRegisteredState), self->frames);
    }
    if (source == self->timer) source->setTimeoutUS(1000000 / kHz);
}

// Each prepared IOSurface is read only while the family owns the swap.
// Both mappings are released before reporting completion to the client.
struct SurfaceLayer {
    IOMemoryDescriptor *memory = nullptr;
    IOMemoryMap *map = nullptr;
    SurfaceScanout::Pixels pixels = {};

    bool open(IOSurface *src, uint32_t maxWidth, uint32_t maxHeight)
    {
        if (!src || ioSurfacePixelFormat(src) != 0x42475241) return false; // BGRA
        uint64_t w = ioSurfaceWidth(src), h = ioSurfaceHeight(src);
        uint64_t base = ioSurfaceBaseOffset(src), stride = ioSurfaceBytesPerRow(src);
        auto *mem = ioSurfaceMemory(src);
        if (!mem || !w || !h || w > maxWidth || h > maxHeight || stride < w * 4 ||
            base > mem->getLength() || h > (mem->getLength() - base) / stride ||
            mem->prepare() != kIOReturnSuccess) return false;
        memory = mem;
        map = mem->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapReadOnly);
        if (!map || !map->getVirtualAddress() || map->getLength() < base + stride * h) return false;
        pixels = {reinterpret_cast<const uint8_t *>(map->getVirtualAddress()) + base,
                  stride, (uint32_t)w, (uint32_t)h};
        return true;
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
    if (!(layers & 3u) || (layers & ~3u)) return false;
    SurfaceLayer main, cursor;
    int32_t x = 0, y = 0;
    if (layers & 1u) {
        if (!main.open(at<IOSurface *>(request, kMainSurface), scan.width, scan.height) ||
            main.pixels.w != scan.width || main.pixels.h != scan.height) return false;
    }
    if (layers & 2u) {
        auto *image = at<IOSurface *>(request, kMainSurface + 8);
        if (image && !cursor.open(image, scan.cursorMax, scan.cursorMax)) return false;
        // Cursor coordinates are unaligned in the pinned swap layout.
        const auto *p = reinterpret_cast<const uint8_t *>(request);
        memcpy(&x, p + 97, sizeof(x));
        memcpy(&y, p + 101, sizeof(y));
    }
    if (!scan.desktop) scan.desktop = static_cast<uint8_t *>(IOMalloc(scan.width * scan.height * 4));
    if (!scan.cursor) scan.cursor = static_cast<uint8_t *>(IOMalloc(scan.cursorBytes));
    if (!scan.desktop || !scan.cursor) return false;
    scan.present((layers & 1u) ? &main.pixels : nullptr, (layers & 2u) ? &cursor.pixels : nullptr, x, y);
    __asm__ volatile("dsb oshst" ::: "memory");
    if ((layers & 1u) && ++frames == 1) IOLog("Surface M5 GOP first BGRA frame\n");
    return true;
}

IOReturn SurfaceDisplay::swap_begin_gated()
{
    using Request = IOMFBSwapIORequest;
    if (!timer) return kIOReturnNotReady;
    auto &current = at<Request *>(this, kCurrentSwap);
    auto &first = at<Request *>(this, kQueueFirst);
    if (pumping || current || !first || dropObsoleteSwaps_gated()) return kIOReturnSuccess;
    dropNoOpSwaps_gated();
    dropAbortedSwaps_gated(false);
    dropDummySwaps_gated();
    auto *request = first;
    if (!request) return kIOReturnSuccess;
    // Dequeue one family-owned TAILQ entry under the work loop gate.
    auto *next = at<Request *>(request, kNext);
    auto **previous = at<Request **>(request, kPrevious);
    if (previous != &first) return kIOReturnError;
    pumping = true;
    current = request;
    iomfbUpdateSwapInfoState(this, request, 2);
    if (next) at<Request **>(next, kPrevious) = previous;
    else at<Request **>(this, kQueueLast) = previous;
    first = next;
    if (!(at<uint32_t>(request, kSwapDrop) & ~8u) && blit(request)) {
        swap_complete_gated();
    } else {
        dropSwap_gated(request, false);
    }
    pumping = false;
    return kIOReturnSuccess;
}

struct FrameInfo {
    uint32_t swapID;
    uint64_t words[5];
};
static_assert(sizeof(FrameInfo) == 48, "IOMFB frame notification");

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
    FrameInfo info = {id, {mach_absolute_time(), 0, at<uint64_t>(req, 912), at<uint32_t>(req, 976), 0}};
    iomfbSwapInfoDispatch(this, &info);
    return kIOReturnSuccess;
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
