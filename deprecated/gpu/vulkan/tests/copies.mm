// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.0.12. Which uses of a picture make the driver copy it. Every combination of a format, a usage, a view and a way of
// drawing, on a texture over an IOSurface and on a private one, a few frames each; and the driver's own count of its copies
// (native/patches/0007) before and after. A window system draws hundreds of such pictures in each frame, and one that is copied
// for its use costs its whole size each time. Run under the name WindowServer against the plug-in and the stand-in kernel by
// native/route.sh; no picture is looked at here.
//     copies <bundle> <device class> <metallib>
// A line for each combination that copies in every frame: format, usage (r read, t target, v view, w write, - none declared),
// view, way, where, and the copies a frame from buffer to image, image to buffer and image to image.
#import <Foundation/Foundation.h>
#import <IOSurface/IOSurface.h>
#import <Metal/Metal.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <string>

@protocol DeviceFactory
- (instancetype)initWithAcceleratorPort:(unsigned)port;
@end
struct Draw { float rect[4]; float size[2]; int origin[2]; float color[4]; };

static const struct { const char *name; MTLPixelFormat format; unsigned bytes; uint32_t surface; } formats[] = {
    {"bgra8", MTLPixelFormatBGRA8Unorm, 4, 'BGRA'}, {"bgra8s", MTLPixelFormatBGRA8Unorm_sRGB, 4, 'BGRA'},
    {"rgba16f", MTLPixelFormatRGBA16Float, 8, 'RGhA'}, {"bgr10a2", MTLPixelFormatBGR10A2Unorm, 4, 'l10r'},
    {"bgr10xr", MTLPixelFormatBGR10_XR, 4, 'w30r'}, {"bgr10xrs", MTLPixelFormatBGR10_XR_sRGB, 4, 'w30r'},
    {"bgra10xr", MTLPixelFormatBGRA10_XR, 8, 'w40a'}, {"r8", MTLPixelFormatR8Unorm, 1, 'L008'},
    {"a8", MTLPixelFormatA8Unorm, 1, 'L008'}, {"rg8", MTLPixelFormatRG8Unorm, 2, '2C08'}, {"r16f", MTLPixelFormatR16Float, 2, 'L00h'}};
static const struct { const char *name; MTLTextureUsage usage; } usages[] = {{"-", 0}, {"r", 1}, {"t", 4}, {"rt", 5}, {"rv", 0x11}, {"rtv", 0x15}, {"rtw", 7}};
static const char *const views[] = {"none", "same", "srgb", "swizzle", "linear"};
// self: a pass reads the picture it draws into, as Core Animation's blurs do. fetch: by the colour a fragment function is given.
static const char *const ways[] = {"sample", "draw+sample", "fetch", "fetch+sample", "self", "split", "twice"};

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc != 4) return 2;
        NSBundle *bundle = [NSBundle bundleWithPath:@(argv[1])];
        Class kind = [bundle load] ? [bundle classNamed:@(argv[2])] : Nil;
        id<MTLDevice> device = kind ? (id<MTLDevice>)[(id<DeviceFactory>)[kind alloc] initWithAcceleratorPort:0] : nil;
        NSError *error = nil;
        id<MTLLibrary> library = [device newLibraryWithURL:[NSURL fileURLWithPath:@(argv[3])] error:&error];
        void *driver = dlopen((std::string(argv[1]) + "/Contents/Frameworks/libvulkan_freedreno.dylib").c_str(), RTLD_NOLOAD | RTLD_LAZY);
        auto *count = driver ? static_cast<uint64_t *>(dlsym(driver, "tu_surface_copies")) : nullptr;
        if (!library || !count) {
            printf("no device, library or count: %s\n", error.description.UTF8String ?: "");
            return 1;
        }
        id<MTLCommandQueue> queue = [device newCommandQueue];
        id<MTLSamplerState> sampler = [device newSamplerStateWithDescriptor:[MTLSamplerDescriptor new]];
        NSMutableDictionary *made = [NSMutableDictionary dictionary];
        auto pipeline = [&](MTLPixelFormat format, const char *fragment, bool blend) {
            NSString *key = [NSString stringWithFormat:@"%lu%s%d", (unsigned long)format, fragment, blend];
            if (!made[key]) {
                auto *d = [MTLRenderPipelineDescriptor new];
                d.vertexFunction = [library newFunctionWithName:@"vs"];
                d.fragmentFunction = [library newFunctionWithName:@(fragment)];
                d.colorAttachments[0].pixelFormat = format;
                if (blend) {
                    d.colorAttachments[0].blendingEnabled = YES;
                    d.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorOne;
                    d.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
                }
                made[key] = [device newRenderPipelineStateWithDescriptor:d error:nil] ?: (id)[NSNull null];
            }
            return made[key] == [NSNull null] ? nil : (id<MTLRenderPipelineState>)made[key];
        };
        auto *target = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:512 height:512 mipmapped:NO];
        target.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        target.storageMode = MTLStorageModePrivate;
        id<MTLTexture> panel = [device newTextureWithDescriptor:target];
        constexpr unsigned width = 300, height = 200, frames = 6;
        const Draw draw = {{0, 0, 100, 100}, {512, 512}, {0, 0}, {1, .5, 0, 1}};
        unsigned drawn = 0, copying = 0;
        for (const auto &f : formats) for (const auto &u : usages) for (const char *v : views) for (const char *w : ways) for (bool own : {false, true}) @autoreleasepool {
            const std::string view = v, way = w;
            if ((view == "srgb" && f.format != MTLPixelFormatBGRA8Unorm) || (view == "linear" && f.format != MTLPixelFormatBGRA8Unorm_sRGB) ||
                (f.format == MTLPixelFormatA8Unorm && way != "sample")) continue;
            // Beside the plug-in's own messages, which say what it refused.
            fprintf(stderr, "copies: %s %s %s %s %s\n", f.name, u.name, v, w, own ? "private" : "surface");
            auto *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:f.format width:width height:height mipmapped:NO];
            d.usage = u.usage;
            d.storageMode = own ? MTLStorageModePrivate : MTLStorageModeShared;
            IOSurfaceRef surface = own ? nullptr : IOSurfaceCreate((__bridge CFDictionaryRef)@{(id)kIOSurfaceWidth: @(width), (id)kIOSurfaceHeight: @(height),
                (id)kIOSurfaceBytesPerElement: @(f.bytes), (id)kIOSurfaceBytesPerRow: @((width * f.bytes + 63) / 64 * 64), (id)kIOSurfacePixelFormat: @(f.surface)});
            id<MTLTexture> picture = own ? [device newTextureWithDescriptor:d] : [device newTextureWithDescriptor:d iosurface:surface plane:0], read = picture;
            if (view == "same") read = [picture newTextureViewWithPixelFormat:f.format];
            if (view == "srgb") read = [picture newTextureViewWithPixelFormat:MTLPixelFormatBGRA8Unorm_sRGB];
            if (view == "linear") read = [picture newTextureViewWithPixelFormat:MTLPixelFormatBGRA8Unorm];
            if (view == "swizzle") read = [picture newTextureViewWithPixelFormat:f.format textureType:MTLTextureType2D levels:NSMakeRange(0, 1) slices:NSMakeRange(0, 1)
                swizzle:MTLTextureSwizzleChannelsMake(MTLTextureSwizzleRed, MTLTextureSwizzleGreen, MTLTextureSwizzleBlue, MTLTextureSwizzleOne)];
            bool good = picture && read;
            uint64_t before[6] = {};
            for (unsigned frame = 0; frame < frames && good; frame++) @autoreleasepool {
                // The first two frames may make something once.
                if (frame == 2) memcpy(before, count, sizeof(before));
                id<MTLCommandBuffer> commands = [queue commandBuffer];
                auto pass = [&](id<MTLTexture> to, const char *fragment, id<MTLTexture> from, bool blend, unsigned draws) {
                    auto *rp = [MTLRenderPassDescriptor renderPassDescriptor];
                    rp.colorAttachments[0].texture = to;
                    rp.colorAttachments[0].loadAction = MTLLoadActionLoad;
                    rp.colorAttachments[0].storeAction = MTLStoreActionStore;
                    id<MTLRenderPipelineState> state = pipeline(to.pixelFormat, fragment, blend);
                    id<MTLRenderCommandEncoder> encoder = state ? [commands renderCommandEncoderWithDescriptor:rp] : nil;
                    if (!encoder) { good = false; return; }
                    [encoder setRenderPipelineState:state];
                    [encoder setVertexBytes:&draw length:sizeof(draw) atIndex:0];
                    [encoder setFragmentBytes:&draw length:sizeof(draw) atIndex:0];
                    [encoder setFragmentSamplerState:sampler atIndex:0];
                    if (from) [encoder setFragmentTexture:from atIndex:0];
                    for (unsigned i = 0; i < draws; i++) [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
                    [encoder endEncoding];
                };
                if (way == "draw+sample" || way == "split") pass(picture, "fill", nil, true, 1);
                if (way == "fetch" || way == "fetch+sample") pass(picture, "fetch", nil, false, 2);
                if (way == "self") pass(picture, "samp", read, true, 2);
                if (way != "fetch" && way != "self") pass(panel, "samp", read, true, way == "twice" ? 2 : 1);
                if (way == "twice") pass(panel, "samp", read, true, 2);
                if (way == "split") pass(picture, "fill", nil, true, 1);
                [commands commit];
                [commands waitUntilCompleted];
                good = good && commands.status == MTLCommandBufferStatusCompleted;
            }
            const uint64_t a = count[0] - before[0], b = count[2] - before[2], c = count[4] - before[4];
            drawn += good;
            if (good && a + b + c) {
                copying++;
                printf("%s %s %s %s %s %.1f %.1f %.1f\n", f.name, u.name, v, w, own ? "private" : "surface", a / double(frames - 2), b / double(frames - 2), c / double(frames - 2));
            }
            if (surface) CFRelease(surface);
        }
        printf("done: %u combinations drawn, %u copy, %s\n", drawn, copying, device.name.UTF8String);
        return 0;
    }
}
