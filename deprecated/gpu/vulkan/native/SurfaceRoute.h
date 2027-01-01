// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// rc15. Which Vulkan driver the Metal front end opens in this process.
//
// The plug-in built by build_route.py is the CPU plug-in's own front end
// (xnulinux 4dd4027, XnuCpuMetalPlugin.mm) with this header in it. The boot
// chooses it ("m7-native", X1ECpuMetal.cpp), and every process that makes a
// Metal device loads it. A process takes the Adreno driver only if the kernel
// admits it and the GPU service stands; if the driver's device does not open
// after that, the front end opens the CPU renderer instead.
//
// rc23: until rc22 only WindowServer took it. Now every process asks, once and
// without waiting: beside WindowServer the kernel has places for some
// (NativeApps), and whoever gets none, or may not open the service from its
// sandbox, draws on the CPU renderer as before. One line for each, with what it
// got, is appended to /private/var/tmp/SurfaceNative-<version>-apps.log.
//
// rc16: WindowServer starts while the kernel is still bringing the GPU up, and
// the driver is chosen once, when the Metal device is made. So it waits for
// the service, up to twenty seconds, before it decides. On the Surface rc15
// asked once, too early, and drew on the CPU for the whole session.
//
// What the front end and the driver say on standard error is kept, up to
// about 8 MiB, in /private/var/tmp/SurfaceNative-<version>-<pid>.log: launchd gives
// a daemon no standard error of its own.
#pragma once
#include "../../../platform/Version.h"
#include <IOKit/IOKitLib.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <dlfcn.h>
#include <thread>
#include <utility>
#include <unistd.h>

namespace surface_watch { inline void start(bool stacks, void (*beat)(uint64_t at, unsigned commits)); }     // SurfaceWatch.h
namespace surface_native {

struct Route {
    bool native = false;
    std::string driver;
};

// Standard error straight into a file of this process, so that the last
// line before a fault is in it. Once a second its size is looked at, and past
// the limit standard error goes nowhere from then on.
inline void capture() {
    static bool done = false;
    if (done) return;
    done = true;
    char path[96];
    snprintf(path, sizeof(path), "/private/var/tmp/SurfaceNative-" SURFACE_VERSION "-%d.log", (int)getpid());
    const int file = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC | O_NOFOLLOW, 0644);
    if (file < 0) return;
    fflush(stderr);
    if (dup2(file, STDERR_FILENO) < 0) {
        close(file);
        return;
    }
    setvbuf(stderr, nullptr, _IOLBF, 0);
    std::thread([file] {
        static constexpr off_t most = 8 << 20;
        off_t synced = 0;
        for (;;) {
            sleep(1);
            struct stat st = {};
            // rc23: what is in the file reaches the disk while the machine still runs. The second
            // WindowServer of rc22 left an empty file: the machine had restarted before it was written.
            if (!fstat(file, &st) && st.st_size != synced) {synced = st.st_size;fsync(file);}
            if (fstat(file, &st) || st.st_size < most) continue;
            (void)!write(file, "\n[the file ends here: 8 MiB]\n", 29);
            const int nowhere = open("/dev/null", O_WRONLY | O_CLOEXEC);
            if (nowhere >= 0) {
                dup2(nowhere, STDERR_FILENO);
                close(nowhere);
            }
            close(file);
            return;
        }
    }).detach();
}

// The kernel admits this process to the native route and its GPU service
// reports no fault. The connection is closed again: the driver opens its own.
// WAITS: WindowServer, which waits for the service and writes down what it was told.
inline bool admitted(bool waits=true) {
    const io_service_t service = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("IOAccelerator"));
    if (!service) {
        if (waits) fprintf(stderr, "SurfaceNative route: no accelerator\n");
        return false;
    }
    io_connect_t connection = 0;
    const kern_return_t opened = IOServiceOpen(service, mach_task_self(), 0x4147, &connection);
    IOObjectRelease(service);
    if (opened) {
        if (waits) fprintf(stderr, "SurfaceNative route: the kernel does not admit this process (%x)\n", opened);
        return false;
    }
    // NativeService.h, {'NTNL', 0x1001, {4, 0}}: is the service up? "Not ready"
    // while nobody has begun to start it, "busy" while the GPU is powering
    // up (rc18), an error once it has failed or closed. Twenty seconds for a
    // service nobody starts, a minute in all for one that is on its way.
    const uint32_t ready[4] = {0x4e544e4cu, 0x1001, 4, 0};
    unsigned tenths = 0;
    kern_return_t up = 0;
    // A tenth of a second between questions. SURFACE_ROUTE_TICK_US shortens it
    // for the host check (route.sh), which then runs these waits in seconds;
    // the counts, and what is printed, stay those of tenths.
    const char *quick = getenv("SURFACE_ROUTE_TICK_US");
    const useconds_t tick = quick && atoi(quick) >= 1000 && atoi(quick) < 100000 ? useconds_t(atoi(quick)) : 100000;
    for (;; ++tenths) {
        up = IOConnectCallStructMethod(connection, 0, ready, sizeof(ready), nullptr, nullptr);
        if (!waits || (up != kIOReturnNotReady && up != kIOReturnBusy) || tenths >= (up == kIOReturnBusy ? 600u : 200u)) break;
        usleep(tick);
    }
    if (waits) fprintf(stderr, "SurfaceNative route: the GPU service answered %x after %u.%u s\n", up, tenths / 10, tenths % 10);
    // NativeAdrenoABI.h: {'NTNL', method 8 (status)} answers {faults, reserved}.
    const uint32_t ask[2] = {0x4e544e4cu, 8};
    uint64_t status[2] = {1, 1};
    size_t size = sizeof(status);
    const kern_return_t asked = IOConnectCallStructMethod(connection, 0, ask, sizeof(ask), status, &size);
    IOServiceClose(connection);
    if (waits) fprintf(stderr, "SurfaceNative route: admitted, status %x faults %llu\n", asked, (unsigned long long)status[0]);
    return !up && !asked && !status[0];
}

// One line about an application, whole or not at all. WindowServer makes the
// file, for every user to append to; a sandboxed process may not reach it.
inline constexpr const char *appsLog = "/private/var/tmp/SurfaceNative-" SURFACE_VERSION "-apps.log";
inline void note(const char *what) {
    const int file = open(appsLog, O_WRONLY | O_APPEND | O_CLOEXEC | O_NOFOLLOW);
    if (file < 0) return;
    struct stat st = {};
    char line[160];
    const int n = snprintf(line, sizeof(line), "%s[%d] %s\n", getprogname() ?: "?", (int)getpid(), what);
    if (!fstat(file, &st) && S_ISREG(st.st_mode) && st.st_size < (1 << 20) && n > 0 && size_t(n) < sizeof(line)) (void)!write(file, line, size_t(n));
    close(file);
}

// rc19. What this process holds in textures, by where Metal keeps them:
// estimates from the descriptors, since the bridge does not say what it
// allocates. rc18 on the Surface ran out of GPU addresses within a minute and
// nothing recorded who held them.
enum { Shared, Private, Memoryless, Borrowed, Surface, Kinds };
struct Tally {
    std::atomic<long long> live[Kinds]{}, bytes[Kinds]{};
    std::atomic<unsigned long long> made[Kinds]{};
    std::atomic<long long> mark{0};
    std::atomic<bool> on{false};
};
inline Tally &tally() {
    static Tally t;
    return t;
}
// Set before a texture is made that has no memory of its own (a view, a
// texture over a buffer: 4) or lies over an IOSurface (5); 0 otherwise.
inline unsigned &hint() {
    static thread_local unsigned next = 0;
    return next;
}
inline unsigned kindOf(unsigned long options) {
    const unsigned hinted = hint();
    hint() = 0;
    if (hinted) return hinted - 1;
    const unsigned mode = (options >> 4) & 15;   // MTLResourceStorageModeShift
    return mode == 3 ? Memoryless : mode == 2 ? Private : Shared;
}
inline unsigned long long textureBytes(unsigned long format, unsigned long long w, unsigned long long h, unsigned long long d,
                                       unsigned long long mips, unsigned long long samples, unsigned long long layers) {
    // Bytes of a texel, roughly: the formats a compositor uses are exact here.
    const unsigned texel = format == 115 || format == 110 || format == 112 || format == 113 || format == 260 ? 8
                         : format == 125 || format == 123 || format == 124 ? 16
                         : format == 1 || (format >= 10 && format <= 14) || format == 253 ? 1
                         : (format >= 20 && format <= 25) || (format >= 30 && format <= 34) || (format >= 40 && format <= 43) || format == 250 ? 2
                         : 4;
    const unsigned long long one = (w ? w : 1) * (h ? h : 1) * (d ? d : 1) * (layers ? layers : 1) * (samples ? samples : 1) * texel;
    return mips > 1 ? one + one / 3 : one;
}
inline void report(const char *why) {
    Tally &t = tally();
    if (!t.on) return;
    static const char *const names[Kinds] = {"shared", "private", "memoryless", "over other memory", "over a surface"};
    char line[512];
    int n = snprintf(line, sizeof(line), "SurfaceNative route: textures (%s):", why);
    for (unsigned k = 0; k < Kinds && n > 0 && size_t(n) < sizeof(line); k++)
        n += snprintf(line + n, sizeof(line) - n, " %s %lld of %llu, %lld MiB;", names[k], t.live[k].load(), t.made[k].load(),
                      t.bytes[k].load() >> 20);
    fprintf(stderr, "%s\n", line);
}
// SIGN is 1 for a texture made and -1 for one released.
inline void texture(int sign, unsigned kind, unsigned long long bytes) {
    Tally &t = tally();
    if (!t.on || kind >= Kinds) return;
    t.live[kind] += sign;
    t.bytes[kind] += sign * (long long)bytes;
    if (sign < 0) return;
    ++t.made[kind];
    // The memory of this process's own: a line each time it has grown by 256 MiB.
    // (SURFACE_ROUTE_TALLY_MB: a smaller step, for the host check.)
    static const long long step = [] {
        const char *text = getenv("SURFACE_ROUTE_TALLY_MB");
        const long long mib = text ? atoll(text) : 0;
        return (mib >= 1 && mib < 256 ? mib : 256) << 20;
    }();
    const long long own = t.bytes[Shared] + t.bytes[Private] + t.bytes[Memoryless];
    long long mark = t.mark.load();
    if (own >= mark + step && t.mark.compare_exchange_strong(mark, own)) report("grown");
}

// 27.3-0.0.11. What the Adreno driver has copied between buffers and images since it was loaded (its own count, patch 0007):
// calls and KiB. A texture that the front end keeps as a second image beside an IOSurface is filled by such a copy before each
// use; one that lies over the surface's own pages is not. A line each ten seconds, from the thread that commits.
inline std::string &copyDriver() {
    static std::string path;
    return path;
}
// 27.3-0.0.12. Which copies those were (patch 0008): the eight shapes with the most bytes since the last line, each as
// direction (0 buffer to image, 1 image to buffer, 2 image to image), Mesa's number of the format, size, layers and how often.
// Only the thread that commits comes here.
inline void shapes(void *driver, uint64_t at) {
    constexpr unsigned places = 128;
    static const uint64_t *table = static_cast<const uint64_t *>(dlsym(driver, "tu_surface_shapes"));
    static uint64_t before[places];
    if (!table) return;
    struct Shape { uint64_t word, times, texels; } best[8] = {};
    for (unsigned i = 0; i < places; i++) {
        const uint64_t word = __atomic_load_n(&table[2 * i], __ATOMIC_RELAXED), all = __atomic_load_n(&table[2 * i + 1], __ATOMIC_RELAXED);
        Shape now = {word, all - before[i], 0};
        before[i] = all;
        // By texels: the bytes of one are at most eight here, and what is large in one order is large in the other.
        now.texels = now.times * (word & 0xffff) * (word >> 16 & 0xffff) * (word >> 32 & 0xffff);
        for (Shape &b : best) if (now.texels > b.texels) std::swap(b, now);
    }
    char line[640];
    int n = 0;
    for (const Shape &b : best) {
        if (!b.times || n < 0 || size_t(n) >= sizeof(line) - 64) break;
        n += snprintf(line + n, sizeof(line) - size_t(n), " %u:%u:%ux%ux%u*%llu", unsigned(b.word >> 62) - 1, unsigned(b.word >> 48 & 0x3fff),
                      unsigned(b.word >> 16 & 0xffff), unsigned(b.word & 0xffff), unsigned(b.word >> 32 & 0xffff), (unsigned long long)b.times);
    }
    if (n > 0) fprintf(stderr, "SurfaceNative route: copied: at=%llu%s\n", (unsigned long long)at, line);
}
inline void copies(uint64_t at, unsigned commits) {
    static std::atomic<const uint64_t *> counts{nullptr};
    static std::atomic<unsigned> lines{0};
    static void *driver = nullptr;
    const uint64_t *c = counts.load(std::memory_order_relaxed);
    if (!c) {
        // The front end has loaded the driver by now. One from before the count has no such name: no line then.
        driver = copyDriver().empty() ? nullptr : dlopen(copyDriver().c_str(), RTLD_NOLOAD | RTLD_LAZY);
        c = driver ? static_cast<const uint64_t *>(dlsym(driver, "tu_surface_copies")) : nullptr;
        if (!c) return;
        counts.store(c, std::memory_order_relaxed);
    }
    if (lines.fetch_add(1, std::memory_order_relaxed) >= 4000) return;
    unsigned long long v[6];
    for (unsigned i = 0; i < 6; i++) v[i] = __atomic_load_n(&c[i], __ATOMIC_RELAXED);
    fprintf(stderr, "SurfaceNative route: copies: at=%llu commits=%u to-image %llu, %llu KiB; to-buffer %llu, %llu KiB; image-to-image %llu, %llu KiB\n",
            (unsigned long long)at, commits, v[0], v[1] >> 10, v[2], v[3] >> 10, v[4], v[5] >> 10);
    shapes(driver, at);
}

// OWN is this bundle's Contents directory.
inline Route choose(const std::string &own) {
    Route route;
    const char *name = getprogname();
    if (!name || own.empty()) return route;
    const bool desktop = !strcmp(name, "WindowServer");
    if (!desktop) {
        // SURFACE_ROUTE_CPU=1: this process alone stays on the CPU renderer, to compare the two.
        const char *cpu = issetugid() ? nullptr : getenv("SURFACE_ROUTE_CPU");
        const std::string app = own + "/Frameworks/libvulkan_freedreno.dylib";
        struct stat is = {};
        const char *got = cpu && !strcmp(cpu, "1") ? "CPU: asked for" : stat(app.c_str(), &is) || !S_ISREG(is.st_mode) ? "CPU: no driver" :
                          !admitted(false) ? "CPU: no place, or no GPU service" : nullptr;
        note(got ? got : "GPU");
        if (got) return route;
        setenv("TU_DARWIN_SERVICE", "IOAccelerator", 1);
        route.native = true;
        route.driver = app;
        return route;
    }
    capture();
    const int apps = open(appsLog, O_WRONLY | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0666);
    if (apps >= 0) {
        fchmod(apps, 0666);     // past the umask; nothing where another user made it
        close(apps);
    }
    const std::string driver = own + "/Frameworks/libvulkan_freedreno.dylib";
    struct stat st = {};
    if (stat(driver.c_str(), &st) || !S_ISREG(st.st_mode)) {
        fprintf(stderr, "SurfaceNative route: %s[%d] has no Adreno driver beside it: the CPU renderer\n", name, (int)getpid());
        return route;
    }
    if (!admitted()) {
        fprintf(stderr, "SurfaceNative route: %s[%d] draws on the CPU renderer\n", name, (int)getpid());
        return route;
    }
    // The driver looks for "IOAcceleratorES" unless it is told the service's name.
    setenv("TU_DARWIN_SERVICE", "IOAccelerator", 1);
    // rc20: the driver chooses between tiled and direct rendering itself again.
    // rc19 forced direct rendering for the Dock's sake: the Dock stayed garbled
    // (its cause was the texture layout, GpuNative.h). No difference in speed
    // was measured either way: rc18, rc19 and rc20 take 8 to 57 ms a submission.
    tally().on = true;
    copyDriver() = driver;
    surface_watch::start(true, copies);
    fprintf(stderr, "SurfaceNative route: %s[%d] opens the Adreno driver\n", name, (int)getpid());
    route.native = true;
    route.driver = driver;
    return route;
}

// 27.3-0.0.8. Whether CALLER, a return address, is in macOS's OpenGL renderer.
// It draws through the Metal device, and asks it for the family Apple7, then
// Apple5. Neither: "Unknown GPU!!", and the process ends. Safari was ended so
// about two seconds after its start (found by the UniXNU port to the Xiaomi
// Pad 8 Pro, in its commit e7fcd43b; gl_check.mm shows it on a Mac). The
// device is in neither, and everybody else is told so as before.
inline bool openGL(const void *caller) {
    Dl_info is = {};
    const uintptr_t at = uintptr_t(caller) & ((uintptr_t(1) << 47) - 1);    // without a signature
    return dladdr(reinterpret_cast<const void *>(at), &is) && is.dli_fname && strstr(is.dli_fname, "/AppleMetalOpenGLRenderer.bundle/");
}

// The driver's own shader cache, beside the front end's, where one may be kept.
inline void cache(const char *directory) {
    if (!directory || !directory[0]) return;
    char path[600];
    const int n = snprintf(path, sizeof(path), "%s/mesa-adreno", directory);
    if (n <= 0 || size_t(n) >= sizeof(path)) return;
    mkdir(path, 0700);
    setenv("MESA_SHADER_CACHE_DIR", path, 0);
    setenv("MESA_SHADER_CACHE_MAX_SIZE", "256M", 0);
}

#ifdef __OBJC__
// rc20. One question of the device, once: does the GPU read a tiled texture
// as the driver laid it out on the CPU? The front end writes a shared
// texture's texels without the GPU (VK_EXT_host_image_copy), by the layout the
// kernel told the driver of, and the GPU reads it by what its registers say.
// On the Surface the two differed until rc20, and nothing recorded it.
inline void layoutCheck(id<MTLDevice> dev) {
    static bool done = false;
    if (done || !dev) return;
    done = true;
    @autoreleasepool {
        static const struct { MTLPixelFormat format; const char *name; unsigned bytes, side; } cases[] = {
            {MTLPixelFormatRGBA8Unorm, "RGBA8", 4, 256}, {MTLPixelFormatRGBA8Unorm, "RGBA8", 4, 1024},
            {MTLPixelFormatR8Unorm, "R8", 1, 1024}, {MTLPixelFormatRGBA16Float, "RGBA16Float", 8, 512},
        };
        id<MTLCommandQueue> queue = [dev newCommandQueue];
        for (const auto &c : cases) {
            const size_t row = size_t(c.side) * c.bytes, all = row * c.side;
            MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:c.format width:c.side height:c.side mipmapped:NO];
            d.storageMode = MTLStorageModeShared;
            d.usage = MTLTextureUsageShaderRead;
            id<MTLTexture> texture = [dev newTextureWithDescriptor:d];
            id<MTLBuffer> back = [dev newBufferWithLength:all options:MTLResourceStorageModeShared];
            unsigned char *wrote = (unsigned char *)malloc(all);
            if (!queue || !texture || !back || !back.contents || !wrote) {
                fprintf(stderr, "SurfaceNative route: written on the CPU, read by the GPU: %s %ux%u could not be set up\n", c.name, c.side, c.side);
                free(wrote);
                continue;
            }
            // Every texel says where it is. (A half float of any bits is copied as it is.)
            for (size_t i = 0; i < all; i++) {
                const size_t texel = i / c.bytes;
                wrote[i] = (unsigned char)((texel * 2654435761u) >> (8 * (i % c.bytes % 4)) ^ (i % c.bytes) * 29);
            }
            memset(back.contents, 0x5a, all);
            [texture replaceRegion:MTLRegionMake2D(0, 0, c.side, c.side) mipmapLevel:0 withBytes:wrote bytesPerRow:row];
            id<MTLCommandBuffer> commands = [queue commandBuffer];
            id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
            [blit copyFromTexture:texture sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(c.side, c.side, 1)
                         toBuffer:back destinationOffset:0 destinationBytesPerRow:row destinationBytesPerImage:all];
            [blit endEncoding];
            [commands commit];
            [commands waitUntilCompleted];
            const unsigned char *read = (const unsigned char *)back.contents;
            size_t wrong = 0, first = 0;
            for (size_t t = 0; t < all / c.bytes; t++)
                if (memcmp(read + t * c.bytes, wrote + t * c.bytes, c.bytes)) {
                    if (!wrong) first = t;
                    ++wrong;
                }
            if (!wrong) fprintf(stderr, "SurfaceNative route: written on the CPU, read by the GPU: %s %ux%u exact\n", c.name, c.side, c.side);
            else fprintf(stderr, "SurfaceNative route: written on the CPU, read by the GPU: %s %ux%u wrong in %zu of %zu texels, the first at %zu,%zu\n",
                         c.name, c.side, c.side, wrong, all / c.bytes, first % c.side, first / c.side);
            free(wrote);
        }
    }
}
#endif

inline void opened(bool device, const char *error) {
    const char *name = getprogname();
    if (!name || strcmp(name, "WindowServer")) {
        if (!device) note("CPU: the Adreno device did not open");
        return;
    }
    if (device) fprintf(stderr, "SurfaceNative route: the Adreno device is open\n");
    else fprintf(stderr, "SurfaceNative route: the Adreno device did not open (%s): the CPU renderer\n", error ? error : "?");
}

}  // namespace surface_native
