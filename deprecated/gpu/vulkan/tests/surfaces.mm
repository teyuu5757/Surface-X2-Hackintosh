// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.0.14. Pictures of the sizes the Surface's desktop has, each read as the window system reads it, and the driver's own
// count of its copies (native/patches/0007) before and after. 27.3-0.0.13 copied 24 to 38 MiB in each frame on the Surface and
// none in tests/gpu/copies.mm, whose one size, 300 x 200, is whole in every respect: a surface ends with its last page, a video's
// rows lie further apart than its texels need, and an image in memory lies as Core Animation was told that it may. Run under
// the name WindowServer against the plug-in and the stand-in kernel by native/route.sh, with pages of 4 KiB (KMD_PAGE) as there.
//     surfaces <bundle> <device class> <metallib of copies.metal> [passes]
// A line for each picture that is copied, and one for the memory of Core Animation's memoryless textures. With "passes" only eight
// passes over the whole screen that draw little, with a memoryless texture beside it, for the capture of the commands.
#import <Foundation/Foundation.h>
#import <IOSurface/IOSurface.h>
#import <Metal/Metal.h>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <string>
#include <sys/mman.h>
#include <vector>

@protocol DeviceFactory
- (instancetype)initWithAcceleratorPort:(unsigned)port;
@end
struct Draw { float rect[4]; float size[2]; int origin[2]; float color[4]; };
static size_t up(size_t n, size_t to) { return (n + to - 1) / to * to; }

// One plane of BYTES a texel, or two (luma, and chroma of half the size), rows ROW apart, in whole pages of 4 KiB.
static IOSurfaceRef surface(int w, int h, uint32_t format, int bytes, size_t row, bool two, size_t first) {
    NSMutableDictionary *d = [@{(id)kIOSurfaceWidth: @(w), (id)kIOSurfaceHeight: @(h), (id)kIOSurfacePixelFormat: @(format)} mutableCopy];
    size_t end = first + row * h;
    if (two) {
        const size_t chroma = end;
        end += row * (h / 2);
        d[(id)kIOSurfacePlaneInfo] = @[
            @{(id)kIOSurfacePlaneWidth: @(w), (id)kIOSurfacePlaneHeight: @(h), (id)kIOSurfacePlaneBytesPerElement: @(bytes),
              (id)kIOSurfacePlaneBytesPerRow: @(row), (id)kIOSurfacePlaneOffset: @(first), (id)kIOSurfacePlaneSize: @(row * h)},
            @{(id)kIOSurfacePlaneWidth: @(w / 2), (id)kIOSurfacePlaneHeight: @(h / 2), (id)kIOSurfacePlaneBytesPerElement: @(bytes * 2),
              (id)kIOSurfacePlaneBytesPerRow: @(row), (id)kIOSurfacePlaneOffset: @(chroma), (id)kIOSurfacePlaneSize: @(row * (h / 2))}];
    } else {
        d[(id)kIOSurfaceBytesPerElement] = @(bytes);
        d[(id)kIOSurfaceBytesPerRow] = @(row);
    }
    d[(id)kIOSurfaceAllocSize] = @(up(end, 4096));
    return IOSurfaceCreate((__bridge CFDictionaryRef)d);
}

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc != 4 && argc != 5) return 2;
        NSBundle *bundle = [NSBundle bundleWithPath:@(argv[1])];
        Class kind = [bundle load] ? [bundle classNamed:@(argv[2])] : Nil;
        id<MTLDevice> device = kind ? (id<MTLDevice>)[(id<DeviceFactory>)[kind alloc] initWithAcceleratorPort:0] : nil;
        id<MTLLibrary> library = [device newLibraryWithURL:[NSURL fileURLWithPath:@(argv[3])] error:nil];
        void *driver = dlopen((std::string(argv[1]) + "/Contents/Frameworks/libvulkan_freedreno.dylib").c_str(), RTLD_NOLOAD | RTLD_LAZY);
        auto *count = driver ? static_cast<uint64_t *>(dlsym(driver, "tu_surface_copies")) : nullptr;
        if (!library || !count) { puts("no device, library or count"); return 1; }
        id<MTLCommandQueue> queue = [device newCommandQueue];
        id<MTLSamplerState> sampler = [device newSamplerStateWithDescriptor:[MTLSamplerDescriptor new]];
        const auto pipeline = [&](const char *fragment, MTLPixelFormat format) {
            auto *d = [MTLRenderPipelineDescriptor new];
            d.vertexFunction = [library newFunctionWithName:@"vs"];
            d.fragmentFunction = [library newFunctionWithName:@(fragment)];
            d.colorAttachments[0].pixelFormat = format;
            return [device newRenderPipelineStateWithDescriptor:d error:nil];
        };
        const auto texture = [&](MTLPixelFormat format, int w, int h, MTLTextureUsage usage, MTLStorageMode mode) {
            auto *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:w height:h mipmapped:NO];
            d.usage = usage;
            d.storageMode = mode;
            return d;
        };
        id<MTLRenderPipelineState> sample = pipeline("samp", MTLPixelFormatBGRA8Unorm);
        id<MTLTexture> panel = [device newTextureWithDescriptor:texture(MTLPixelFormatBGRA8Unorm, 512, 512, 5, MTLStorageModePrivate)];
        const Draw draw = {{0, 0, 100, 100}, {512, 512}, {0, 0}, {1, .5, 0, 1}};
        const auto encode = [&](id<MTLCommandBuffer> commands, id<MTLTexture> to, id<MTLRenderPipelineState> state, id<MTLTexture> from, bool keep) {
            auto *pass = [MTLRenderPassDescriptor renderPassDescriptor];
            pass.colorAttachments[0].texture = to;
            pass.colorAttachments[0].loadAction = keep ? MTLLoadActionLoad : MTLLoadActionClear;
            pass.colorAttachments[0].storeAction = keep ? MTLStoreActionStore : MTLStoreActionDontCare;
            id<MTLRenderCommandEncoder> encoder = [commands renderCommandEncoderWithDescriptor:pass];
            [encoder setRenderPipelineState:state];
            [encoder setVertexBytes:&draw length:sizeof(draw) atIndex:0];
            [encoder setFragmentBytes:&draw length:sizeof(draw) atIndex:0];
            [encoder setFragmentSamplerState:sampler atIndex:0];
            if (from) [encoder setFragmentTexture:from atIndex:0];
            for (int i = 0; i < 2; i++) [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
            [encoder endEncoding];
        };
        if (argc == 5) {
            // 27.3-0.0.15: the driver must draw these straight into memory. 27.3-0.0.14 cut each into tiles, which reads the screen in
            // and writes it back whole, and the desktop was slower for it.
            const int w = 2880, h = 1920;
            IOSurfaceRef s = surface(w, h, 'BGRA', 4, w * 4, false, 0);
            id<MTLTexture> screen = [device newTextureWithDescriptor:texture(MTLPixelFormatBGRA8Unorm, w, h, 5, MTLStorageModeShared) iosurface:s plane:0];
            auto *d = [MTLRenderPipelineDescriptor new];
            d.vertexFunction = [library newFunctionWithName:@"vs"];
            d.fragmentFunction = [library newFunctionWithName:@"fill"];
            d.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
            d.colorAttachments[1].pixelFormat = MTLPixelFormatRGBA16Float;
            id<MTLRenderPipelineState> state = [device newRenderPipelineStateWithDescriptor:d error:nil];
            unsigned done = 0;
            for (int i = 0; i < 8; i++) @autoreleasepool {
                auto *pass = [MTLRenderPassDescriptor renderPassDescriptor];
                pass.colorAttachments[0].texture = screen;
                pass.colorAttachments[0].loadAction = MTLLoadActionLoad;
                pass.colorAttachments[0].storeAction = MTLStoreActionStore;
                pass.colorAttachments[1].texture = [device newTextureWithDescriptor:texture(MTLPixelFormatRGBA16Float, w, h, 5, MTLStorageModeMemoryless)];
                pass.colorAttachments[1].loadAction = MTLLoadActionDontCare;
                pass.colorAttachments[1].storeAction = MTLStoreActionDontCare;
                id<MTLCommandBuffer> commands = [queue commandBuffer];
                id<MTLRenderCommandEncoder> encoder = [commands renderCommandEncoderWithDescriptor:pass];
                [encoder setRenderPipelineState:state];
                [encoder setVertexBytes:&draw length:sizeof(draw) atIndex:0];
                [encoder setFragmentBytes:&draw length:sizeof(draw) atIndex:0];
                for (int n = 0; n < 6; n++) [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
                [encoder endEncoding];
                [commands commit];
                [commands waitUntilCompleted];
                done += commands.status == MTLCommandBufferStatusCompleted;
            }
            printf("done: %u passes, %s\n", done, device.name.UTF8String);
            return 0;
        }
        unsigned read = 0, copying = 0, refused = 0, between = 0;
        const auto look = [&](id<MTLTexture> picture, NSString *name) {
            uint64_t before[6] = {};
            bool good = picture != nil;
            for (unsigned frame = 0; frame < 4 && good; frame++) @autoreleasepool {
                if (frame == 2) memcpy(before, count, sizeof(before));      // the first two may make something once
                id<MTLCommandBuffer> commands = [queue commandBuffer];
                encode(commands, panel, sample, picture, true);
                [commands commit];
                [commands waitUntilCompleted];
                good = commands.status == MTLCommandBufferStatusCompleted;
            }
            const uint64_t times = count[0] + count[2] + count[4] - before[0] - before[2] - before[4];
            const uint64_t bytes = count[1] + count[3] + count[5] - before[1] - before[3] - before[5];
            read += good;
            refused += !good;
            copying += good && times;
            if (!good || times) printf("%s: %s, %.1f copies and %llu KiB a frame\n", name.UTF8String, good ? "copied" : "refused", times / 2., bytes / 2048);
        };
        // Windows, from the log of 27.3-0.0.13, and the same sizes in half floats and ten bits.
        static const int windows[][2] = {{300, 200}, {3414, 1920}, {2880, 1920}, {2880, 90}, {2614, 1574}, {2648, 1574}, {2648, 1678}, {1860, 1046}, {2614, 2170},
            {1018, 205}, {661, 199}, {848, 198}, {600, 198}, {500, 500}, {749, 994}, {744, 990}, {1126, 1238}, {3022, 338}, {2072, 2086}, {2073, 1269}, {1523, 870}, {273, 42}, {1, 1}};
        static const struct { MTLPixelFormat format; uint32_t code; int bytes; const char *name; } plain[] = {
            {MTLPixelFormatBGRA8Unorm, 'BGRA', 4, "bgra8"}, {MTLPixelFormatRGBA16Float, 'RGhA', 8, "rgba16f"}, {MTLPixelFormatBGR10A2Unorm, 'l10r', 4, "bgr10a2"}};
        for (const auto &f : plain) for (const auto &w : windows) @autoreleasepool {
            IOSurfaceRef s = surface(w[0], w[1], f.code, f.bytes, up(size_t(w[0]) * f.bytes, 64), false, 0);
            look([device newTextureWithDescriptor:texture(f.format, w[0], w[1], MTLTextureUsageShaderRead, MTLStorageModeShared) iosurface:s plane:0],
                 [NSString stringWithFormat:@"window %d x %d %s", w[0], w[1], f.name]);
            CFRelease(s);
        }
        // Videos: 8 and 10 bits, whole and by planes, rows as wide as the picture and further apart, the first plane at a header.
        for (const auto &v : (const int[][2]){{3840, 2160}, {1920, 1080}, {1440, 1080}, {1280, 718}}) for (int bytes : {1, 2}) for (size_t more : {0, 64, 512}) for (size_t first : {0, 64}) @autoreleasepool {
            const size_t row = up(size_t(v[0]) * bytes, 64) + more;
            IOSurfaceRef s = surface(v[0], v[1], bytes == 2 ? 'x420' : '420v', bytes, row, true, first);
            NSString *name = [NSString stringWithFormat:@"video %d x %d, %d bits, rows of %zu, from %zu", v[0], v[1], bytes == 2 ? 10 : 8, row, first];
            look([device newTextureWithDescriptor:texture(MTLPixelFormat(bytes == 2 ? 505 : 500), v[0], v[1], MTLTextureUsageShaderRead, MTLStorageModeShared) iosurface:s plane:0], name);
            for (int plane : {0, 1})
                look([device newTextureWithDescriptor:texture(bytes == 2 ? (plane ? MTLPixelFormatRG16Unorm : MTLPixelFormatR16Unorm) : (plane ? MTLPixelFormatRG8Unorm : MTLPixelFormatR8Unorm),
                         v[0] / (plane + 1), v[1] / (plane + 1), MTLTextureUsageShaderRead, MTLStorageModeShared) iosurface:s plane:plane], [name stringByAppendingFormat:@", plane %d", plane]);
            CFRelease(s);
        }
        // Images in memory. Core Animation lays a texture over one whose rows and start are as the device asks.
        for (const auto &f : plain) for (const auto &w : windows) @autoreleasepool {
            const size_t align = [device minimumLinearTextureAlignmentForPixelFormat:f.format], row = up(size_t(w[0]) * f.bytes, align);
            for (size_t first : {size_t(0), align}) {
                const size_t length = up(first + row * w[1], 16384);
                void *bytes = mmap(nullptr, length, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
                id<MTLBuffer> buffer = [device newBufferWithBytesNoCopy:bytes length:length options:MTLResourceStorageModeShared deallocator:^(void *p, NSUInteger n) { munmap(p, n); }];
                look([buffer newTextureWithDescriptor:texture(f.format, w[0], w[1], MTLTextureUsageShaderRead, MTLStorageModeShared) offset:first bytesPerRow:row],
                     [NSString stringWithFormat:@"image %d x %d %s, rows of %zu, from %zu", w[0], w[1], f.name, row, first]);
            }
        }
        // 27.3-0.0.15: icons and labels, rows apart as Core Animation lays them (64 bytes). Those that begin between two lines of 64
        // bytes, where the hardware cannot, are copied; 27.3-0.0.13 read them from a wrong place.
        const unsigned whole = copying;
        static const struct { MTLPixelFormat format; int bytes; const char *name; } icon[] = {
            {MTLPixelFormatA8Unorm, 1, "a8"}, {MTLPixelFormatBGRA8Unorm, 4, "bgra8"}, {MTLPixelFormatRGBA16Float, 8, "rgba16f"}};
        for (const auto &f : icon)
            for (const auto &w : (const int[][2]){{13, 18}, {26, 36}, {32, 32}, {38, 46}, {44, 44}, {48, 38}, {91, 48}, {144, 144}, {154, 48}, {299, 48}, {468, 36}}) for (size_t first : {0, 64, 32, 48}) @autoreleasepool {
                const size_t row = up(size_t(w[0]) * f.bytes, 64), length = up(first + row * w[1], 16384);
                void *bytes = mmap(nullptr, length, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
                id<MTLBuffer> buffer = [device newBufferWithBytesNoCopy:bytes length:length options:MTLResourceStorageModeShared deallocator:^(void *p, NSUInteger n) { munmap(p, n); }];
                const unsigned was = copying;
                look([buffer newTextureWithDescriptor:texture(f.format, w[0], w[1], MTLTextureUsageShaderRead, MTLStorageModeShared) offset:first bytesPerRow:row],
                     [NSString stringWithFormat:@"icon %d x %d %s, rows of %zu, from %zu", w[0], w[1], f.name, row, first]);
                if (first % 64) { between += copying - was; copying = was; }
            }
        printf("icons: %u copied that begin between two lines, %u others\n", between, copying - whole);
        printf("done: %u pictures read, %u copied, %u refused, rows of images %lu, %s\n", read, copying, refused,
               (unsigned long)[device minimumLinearTextureAlignmentForPixelFormat:MTLPixelFormatBGRA8Unorm], device.name.UTF8String);
        // 27.3-0.0.15. Memoryless textures as Core Animation makes them while a window opens: two for each frame, larger each time,
        // gone with it, up to the screen; then the same again after a rest. How often the driver asked the kernel
        // for 4 MiB and more.
        auto *asked = reinterpret_cast<uint64_t (*)()>(dlsym(RTLD_DEFAULT, "kmd_host_large"));
        auto *held = reinterpret_cast<uint64_t (*)()>(dlsym(RTLD_DEFAULT, "kmd_host_bytes"));
        id<MTLRenderPipelineState> fetches[2] = {pipeline("fetch", MTLPixelFormatBGRA8Unorm), pipeline("fetch", MTLPixelFormatRGBA16Float)};
        uint64_t kernel[3] = {}, most = 0;
        for (int time = 0; time < 3; time++) {
            const uint64_t first = asked ? asked() : 0;
            for (int step = 0; step < 24; step++) @autoreleasepool {
                id<MTLCommandBuffer> commands = [queue commandBuffer];
                for (MTLPixelFormat format : {MTLPixelFormatBGRA8Unorm, MTLPixelFormatRGBA16Float}) {
                    id<MTLTexture> t = [device newTextureWithDescriptor:texture(format, 576 + 96 * step, 384 + 64 * step, MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, MTLStorageModeMemoryless)];
                    encode(commands, t, format == MTLPixelFormatBGRA8Unorm ? fetches[0] : fetches[1], nil, false);
                }
                [commands commit];
                [commands waitUntilCompleted];
                if (held && held() > most) most = held();
            }
            kernel[time] = asked ? asked() - first : 0;
            if (time < 2) usleep(2500000);
        }
        printf("memoryless: 48 textures for a window that opens; the kernel was asked %llu, %llu, %llu times; it gave %llu MiB at most\n",
               (unsigned long long)kernel[0], (unsigned long long)kernel[1], (unsigned long long)kernel[2], (unsigned long long)(most >> 20));
    }
    return 0;
}
