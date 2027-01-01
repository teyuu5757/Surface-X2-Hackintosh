// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Whether surfaces keep what is in them, and how long the GPU needs for them, while the kernel takes their pages from the GPU and gives them back: after a
// pause, when memory is short, and when their owner lets go of them. For changes of what the GPU's core does with idle surfaces (TurnipMetal's
// kernel/GpuResidency.cpp).
//
//   clang++ -std=c++20 -O2 -fobjc-arc diagnostics/gpusurfaces.mm -framework Foundation -framework Metal -framework IOSurface -o gpusurfaces
//   gpusurfaces              the pause, both directions between the processor and the GPU, purgeable surfaces
//   gpusurfaces pressure     that, and memory filled until the system says it is short, at most MOST, never beyond 2 GiB of swap
//   gpusurfaces beside N     for N seconds a small job 60 times a second: how long each takes, for a run beside a long one. Start it first: it fills its
//                            surfaces before it measures, and a long job that holds the GPU would hold that up, too
//   gpusurfaces busy MS N    the long one: about so many milliseconds (2500 at most) in N parts, one behind the other, which ends by itself
//
// Each pixel is made of its place, the surface's number and how often it was written, so a page that belongs elsewhere or is old shows.
#import <Foundation/Foundation.h>
#import <IOSurface/IOSurface.h>
#import <Metal/Metal.h>
#include <algorithm>
#include <sys/mman.h>
#include <sys/sysctl.h>
#include <time.h>
#include <unistd.h>
#include <vector>

namespace {

constexpr int Width = 2880, Height = 1920, Count = 12;      // the panel's size; 253 MiB in all
constexpr size_t Step = 256ull << 20, MostSwap = 2ull << 30;

NSString *const source = @R"METAL(
#include <metal_stdlib>
using namespace metal;
static uint4 pixel(uint2 at, uint salt) {
    uint v = (at.x * 0x9e3779b1u) ^ (at.y * 0x85ebca77u) ^ (salt * 0xc2b2ae3du);
    v ^= v >> 15; v *= 0x2c1b3c6du; v ^= v >> 12;
    return uint4(v, v >> 8, v >> 16, v >> 24) & 255;
}
kernel void fill(texture2d<float, access::write> to [[texture(0)]], constant uint &salt [[buffer(0)]], uint2 at [[thread_position_in_grid]]) {
    to.write(float4(pixel(at, salt)) / 255, at);
}
kernel void look(texture2d<float, access::read> from [[texture(0)]], constant uint &salt [[buffer(0)]], device atomic_uint &wrong [[buffer(1)]],
                 uint2 at [[thread_position_in_grid]]) {
    if (any(uint4(round(from.read(at) * 255)) != pixel(at, salt))) atomic_fetch_add_explicit(&wrong, 1, memory_order_relaxed);
}
kernel void work(device uint *v [[buffer(0)]], constant uint &n [[buffer(1)]], uint i [[thread_position_in_grid]]) {
    uint x = v[i];
    for (uint k = 0; k < n; k++) x = x * 1664525 + 1013904223 + (x >> 7);
    v[i] = x;
}
)METAL";

// The same for the processor; red, green, blue, alpha.
void pixel(uint32_t x, uint32_t y, uint32_t salt, uint8_t out[4]) {
    uint32_t v = (x * 0x9e3779b1u) ^ (y * 0x85ebca77u) ^ (salt * 0xc2b2ae3du);
    v ^= v >> 15, v *= 0x2c1b3c6du, v ^= v >> 12;
    for (int i = 0; i < 4; i++) out[i] = uint8_t(v >> 8 * i);
}

id<MTLDevice> device;
id<MTLCommandQueue> queue;
id<MTLComputePipelineState> filling, looking;
unsigned right, wrong;

struct Surface {
    IOSurfaceRef memory = nullptr;
    id<MTLTexture> texture;
    uint32_t salt = 0;
};
std::vector<Surface> surfaces;

double now() { return double(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)) / 1e6; }
void judge(bool ok, NSString *what) {
    ok ? right++ : wrong++;
    if (!ok) printf("WRONG %s\n", what.UTF8String);
}
uint64_t number(const char *name) {
    uint64_t value = 0;
    size_t size = sizeof value;
    return sysctlbyname(name, &value, &size, nullptr, 0) ? 0 : value;
}
uint64_t swapUsed() {
    xsw_usage usage = {};
    size_t size = sizeof usage;
    return sysctlbyname("vm.swapusage", &usage, &size, nullptr, 0) ? 0 : usage.xsu_used;
}

// One job for the surfaces from FIRST on. What comes back is how many milliseconds it took, from the commit on.
double run(id<MTLComputePipelineState> state, size_t first, size_t count, id<MTLBuffer> bad = nil) {
    @autoreleasepool {
        id<MTLCommandBuffer> commands = [queue commandBuffer];
        id<MTLComputeCommandEncoder> encoder = [commands computeCommandEncoder];
        [encoder setComputePipelineState:state];
        for (size_t i = first; i < first + count; i++) {
            [encoder setTexture:surfaces[i].texture atIndex:0];
            [encoder setBytes:&surfaces[i].salt length:4 atIndex:0];
            if (bad) [encoder setBuffer:bad offset:4 * i atIndex:1];
            [encoder dispatchThreads:MTLSizeMake(Width, Height, 1) threadsPerThreadgroup:MTLSizeMake(32, 8, 1)];
        }
        [encoder endEncoding];
        const double began = now();
        [commands commit];
        [commands waitUntilCompleted];
        judge(!commands.error, commands.error.localizedDescription ?: @"");
        return now() - began;
    }
}
void write(size_t i) {
    surfaces[i].salt += 1000;
    run(filling, i, 1);
}
double look(size_t first, size_t count, NSString *when) {
    id<MTLBuffer> bad = [device newBufferWithLength:4 * Count options:0];
    const double took = run(looking, first, count, bad);
    for (size_t i = first; i < first + count; i++) {
        const uint32_t pixels = static_cast<uint32_t *>(bad.contents)[i];
        judge(!pixels, [NSString stringWithFormat:@"%@: %u pixels of surface %zu", when, pixels, i]);
    }
    return took;
}

void processor(size_t i, bool writes, NSString *when) {
    Surface &s = surfaces[i];
    if (writes) s.salt += 1000;
    IOSurfaceLock(s.memory, writes ? 0 : kIOSurfaceLockReadOnly, nullptr);
    auto *base = static_cast<uint8_t *>(IOSurfaceGetBaseAddress(s.memory));
    const size_t row = IOSurfaceGetBytesPerRow(s.memory);
    unsigned bad = 0;
    for (uint32_t y = 0; y < Height; y++)
        for (uint32_t x = 0; x < Width; x++) {
            uint8_t want[4], *at = base + y * row + 4 * x;
            pixel(x, y, s.salt, want);
            if (writes) at[2] = want[0], at[1] = want[1], at[0] = want[2], at[3] = want[3];
            else bad += at[2] != want[0] || at[1] != want[1] || at[0] != want[2] || at[3] != want[3];
        }
    IOSurfaceUnlock(s.memory, writes ? 0 : kIOSurfaceLockReadOnly, nullptr);
    if (!writes) judge(!bad, [NSString stringWithFormat:@"%@: the processor finds %u wrong pixels in surface %zu", when, bad, i]);
}

// Memory that does not compress, until the system says that it is short. Gives up at the swap, which the Surface has to have to spare.
void pressure() {
    const uint64_t all = number("hw.memsize"), before = swapUsed(), most = all - (2ull << 30);
    std::vector<void *> taken;
    uint64_t level = 1;
    look(0, Count, @"before memory gets short");
    for (size_t bytes = 0; bytes + Step <= most; bytes += Step) {
        void *part = mmap(nullptr, Step, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
        if (part == MAP_FAILED) break;
        taken.push_back(part);
        arc4random_buf(part, Step);
        level = number("kern.memorystatus_vm_pressure_level") & 0xffffffff;
        if (level > 1 || swapUsed() > before + MostSwap) break;
    }
    printf("memory: took %zu MiB, the system says level %llu (1 is normal), %llu MiB of swap more than before\n", taken.size() * (Step >> 20), level,
           (swapUsed() - std::min(before, swapUsed())) >> 20);
    if (level > 1) usleep(4'000'000);                      // the core looks once a second, and lets a surface be for one more
    const double first = look(0, Count, @"memory is short"), second = look(0, Count, @"memory is short, once more");
    printf("all %d while memory is short: %.2f ms, then %.2f ms\n", Count, first, second);
    for (size_t i = 0; i < Count; i += 3) write(i);
    look(0, Count, @"written while memory is short");
    for (void *part : taken) munmap(part, Step);
    usleep(1'000'000);
    printf("all %d after that: %.2f ms\n", Count, look(0, Count, @"memory is there again"));
}

int beside(double seconds) {
    std::vector<double> took;
    for (double began = now(), next = began; now() < began + seconds * 1e3; next += 1000.0 / 60) {
        took.push_back(run(looking, 0, 1, [device newBufferWithLength:4 * Count options:0]));
        if (const double rest = next + 1000.0 / 60 - now(); rest > 0) usleep(useconds_t(rest * 1e3));
        else next = now() - 1000.0 / 60;
    }
    std::ranges::sort(took);
    printf("%zu small jobs: median %.2f ms, 95 %% %.2f, the longest %.2f\n", took.size(), took[took.size() / 2], took[took.size() * 95 / 100], took.back());
    return wrong != 0;
}

int busy(id<MTLLibrary> library, double ms, int parts) {
    id<MTLComputePipelineState> working = [device newComputePipelineStateWithFunction:[library newFunctionWithName:@"work"] error:nil];
    id<MTLBuffer> values = [device newBufferWithLength:4 << 20 options:0];
    const auto work = [&](uint32_t rounds, int times) {
        id<MTLCommandBuffer> commands = [queue commandBuffer];
        id<MTLComputeCommandEncoder> encoder = [commands computeCommandEncoder];
        [encoder setComputePipelineState:working];
        [encoder setBuffer:values offset:0 atIndex:0];
        [encoder setBytes:&rounds length:4 atIndex:1];
        for (int i = 0; i < times; i++) [encoder dispatchThreads:MTLSizeMake(1 << 20, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)];
        [encoder endEncoding];
        [commands commit];
        [commands waitUntilCompleted];
        judge(!commands.error, commands.error.localizedDescription ?: @"");
        return (commands.GPUEndTime - commands.GPUStartTime) * 1e3;
    };
    double one = 1;
    for (int i = 0; i < 6; i++) one = work(2000, 1);       // the GPU's clock has to come up first
    ms = std::min(ms, 2500.0), parts = std::max(parts, 1);
    const double took = work(uint32_t(std::clamp(2000 * ms / parts / one, 1.0, 4e9)), parts);
    printf("a long job: %d parts of %.1f ms wanted, %.0f ms from first to last\n", parts, ms / parts, took);
    return wrong != 0;
}

}  // namespace

int main(int argc, char **argv) {
    @autoreleasepool {
        device = MTLCreateSystemDefaultDevice() ?: MTLCopyAllDevices().firstObject;
        queue = [device newCommandQueue];
        NSError *error;
        id<MTLLibrary> library = [device newLibraryWithSource:source options:nil error:&error];
        filling = library ? [device newComputePipelineStateWithFunction:[library newFunctionWithName:@"fill"] error:&error] : nil;
        looking = filling ? [device newComputePipelineStateWithFunction:[library newFunctionWithName:@"look"] error:&error] : nil;
        if (!looking) return printf("%s\n", error.localizedDescription.UTF8String ?: "no device"), 1;
        if (argc > 3 && !strcmp(argv[1], "busy")) return busy(library, atof(argv[2]), atoi(argv[3]));
        for (uint32_t i = 0; i < Count; i++) {
            NSDictionary *shape = @{(id)kIOSurfaceWidth: @(Width), (id)kIOSurfaceHeight: @(Height), (id)kIOSurfaceBytesPerElement: @4,
                                    (id)kIOSurfacePixelFormat: @((uint32_t)'BGRA')};
            MTLTextureDescriptor *image = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:Width height:Height
                                                                                         mipmapped:NO];
            image.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
            Surface s;
            s.memory = IOSurfaceCreate((__bridge CFDictionaryRef)shape);
            s.texture = s.memory ? [device newTextureWithDescriptor:image iosurface:s.memory plane:0] : nil;
            s.salt = i + 1;
            if (!s.texture) return puts("no surface"), 1;
            surfaces.push_back(s);
        }
        printf("%s, %d surfaces of %d x %d\n", device.name.UTF8String, Count, Width, Height);
        for (size_t i = 0; i < Count; i++) write(i);
        if (argc > 2 && !strcmp(argv[1], "beside")) return beside(atof(argv[2]));

        look(0, Count, @"at once");
        for (int round = 0; round < 3; round++) {
            const double warm = look(0, Count, @"again");
            usleep(3'200'000);
            const double paused = look(0, Count, @"after a pause");
            printf("all %d: %.2f ms, and %.2f ms after 3.2 s without use\n", Count, warm, paused);
        }
        for (size_t i = 0; i < 3; i++) processor(i, true, @"");
        look(0, 3, @"written by the processor");
        usleep(2'500'000);
        for (size_t i = 3; i < 6; i++) processor(i, true, @"");
        look(0, 6, @"written by the processor after a pause");
        for (size_t i = 6; i < 9; i++) write(i);
        for (size_t i = 6; i < 9; i++) processor(i, false, @"written by the GPU");
        // Let go of, and taken back: what was in them may be gone, what is written then has to stay.
        for (size_t i = 9; i < Count; i++) IOSurfaceSetPurgeable(surfaces[i].memory, kIOSurfacePurgeableVolatile, nullptr);
        look(0, 9, @"while others are let go of");
        usleep(2'500'000);
        for (size_t i = 9; i < Count; i++) {
            uint32_t before = 0;
            judge(!IOSurfaceSetPurgeable(surfaces[i].memory, kIOSurfacePurgeableNonVolatile, &before), @"a surface cannot be taken back");
            if (before != kIOSurfacePurgeableEmpty) look(i, 1, @"taken back with what was in it");
            write(i);
        }
        look(0, Count, @"all after that");
        if (argc > 1 && !strcmp(argv[1], "pressure")) pressure();
        printf("%u right, %u wrong\n", right, wrong);
        return wrong != 0;
    }
}
