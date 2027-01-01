// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Runs the existing Metal front end (XnuCpuMetal: Metal -> metal2vulkan ->
// Vulkan) over whatever Vulkan driver XNU_CPU_METAL_ICD names. With Mesa's
// Adreno driver and the stand-in kernel of mock_kmd.cpp nothing is drawn, so
// this checks only that the front end accepts the driver and that command
// buffers complete; pixels are not compared.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <cstdio>
#include <csignal>
#include <execinfo.h>
#include <unistd.h>
#include <vector>

// The driver below asserts on its own mistakes: say where.
static void aborted(int) {
    void *frames[48];
    backtrace_symbols_fd(frames, backtrace(frames, 48), STDERR_FILENO);
    _exit(134);
}

@protocol DeviceFactory
- (id)initWithAcceleratorPort:(unsigned)port;
@end

int main(int argc, char **argv) {
    @autoreleasepool {
        signal(SIGABRT, aborted);
        if (argc != 3) { fprintf(stderr, "usage: metal_scene <bundle> <device class>\n"); return 2; }
        NSBundle *b = [NSBundle bundleWithPath:@(argv[1])];
        NSError *error = nil;
        if (![b loadAndReturnError:&error]) { fprintf(stderr, "FAIL load: %s\n", error.localizedDescription.UTF8String); return 1; }
        Class cls = [b classNamed:@(argv[2])];
        if (!cls) { fprintf(stderr, "FAIL no class\n"); return 1; }
        id<MTLDevice> device = (id<MTLDevice>)[(id<DeviceFactory>)[cls alloc] initWithAcceleratorPort:0];
        if (!device) { fprintf(stderr, "FAIL no device\n"); return 1; }
        printf("device \"%s\"\n", device.name.UTF8String);
        id<MTLCommandQueue> queue = [device newCommandQueue];
        if (!queue) { fprintf(stderr, "FAIL no queue\n"); return 1; }

        auto *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:1280 height:800 mipmapped:NO];
        td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        td.storageMode = MTLStorageModePrivate;
        id<MTLTexture> target = [device newTextureWithDescriptor:td];
        td.width = td.height = 256;
        td.storageMode = MTLStorageModeShared;
        td.usage = MTLTextureUsageShaderRead;
        id<MTLTexture> image = [device newTextureWithDescriptor:td];
        if (!target || !image) { fprintf(stderr, "FAIL no texture\n"); return 1; }
        std::vector<uint32_t> texels(256 * 256, 0x80808080u);
        [image replaceRegion:MTLRegionMake2D(0, 0, 256, 256) mipmapLevel:0 withBytes:texels.data() bytesPerRow:1024];

        // A window layer: a textured quad, source-over, the way a compositor draws.
        NSString *source = @"#include <metal_stdlib>\nusing namespace metal;\n"
            "struct V { float4 position [[position]]; float2 uv; };\n"
            "vertex V vs(uint id [[vertex_id]]) { float2 p = float2(id & 1, id >> 1); V v; v.position = float4(p * 1.6 - 0.8, 0, 1); v.uv = p; return v; }\n"
            "fragment float4 fs(V v [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]]) { return t.sample(s, v.uv) * float4(1, 1, 1, 0.5); }\n";
        id<MTLLibrary> library = [device newLibraryWithSource:source options:nil error:&error];
        id<MTLRenderPipelineState> pipeline = nil;
        if (library) {
            auto *pd = [MTLRenderPipelineDescriptor new];
            pd.vertexFunction = [library newFunctionWithName:@"vs"];
            pd.fragmentFunction = [library newFunctionWithName:@"fs"];
            pd.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
            pd.colorAttachments[0].blendingEnabled = YES;
            pd.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorOne;
            pd.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
            pd.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
            pd.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
            pipeline = [device newRenderPipelineStateWithDescriptor:pd error:&error];
        }
        printf("library %d pipeline %d%s%s\n", library != nil, pipeline != nil, error ? " error: " : "",
               error ? error.localizedDescription.UTF8String : "");
        id<MTLSamplerState> sampler = [device newSamplerStateWithDescriptor:[MTLSamplerDescriptor new]];

        unsigned completed = 0;
        for (unsigned frame = 0; frame < 3; frame++) {
            id<MTLCommandBuffer> cb = [queue commandBuffer];
            auto *pass = [MTLRenderPassDescriptor renderPassDescriptor];
            pass.colorAttachments[0].texture = target;
            pass.colorAttachments[0].loadAction = MTLLoadActionClear;
            pass.colorAttachments[0].storeAction = MTLStoreActionStore;
            pass.colorAttachments[0].clearColor = MTLClearColorMake(.1, .2, .3, 1);
            id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pass];
            if (pipeline) {
                [enc setRenderPipelineState:pipeline];
                [enc setFragmentTexture:image atIndex:0];
                [enc setFragmentSamplerState:sampler atIndex:0];
                [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
            }
            [enc endEncoding];
            [cb commit];
            [cb waitUntilCompleted];
            printf("frame %u status %lu%s%s\n", frame, (unsigned long)cb.status, cb.error ? " error: " : "",
                   cb.error ? cb.error.localizedDescription.UTF8String : "");
            completed += cb.status == MTLCommandBufferStatusCompleted;
        }
        printf("%s %u of 3 command buffers completed, pipeline %s\n", completed == 3 && pipeline ? "PASS" : "FAIL",
               completed, pipeline ? "compiled" : "missing");
        return completed == 3 && pipeline ? 0 : 1;
    }
}
