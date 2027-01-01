// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.0.9. The plug-in inside the limits that WebKit sets the process that
// draws Safari's pages. On the Surface with 27.3-0.0.8 the Adreno driver did
// not open there, and the pages were drawn by the CPU: the size of a memory page
// may not be asked for. Our kernel answers that since 27.3-0.0.9
// (kernel/patches/surface-desktop/0001-page-size-in-a-sandbox.patch).
//     sandbox_check <bundle> <device class> <metallib> <profile>
// PROFILE is made by route.sh from this Mac's own com.apple.WebKit.GPUProcess.sb:
// what may be asked for with sysctl, and the system calls; with and without what
// our kernel adds. Like WebKit's process,
// this one sets the limits itself, after its libraries are loaded.
#import <Foundation/Foundation.h>
#import <IOSurface/IOSurface.h>
#import <Metal/Metal.h>
#include <cstdio>
#include <unistd.h>

extern "C" int sandbox_init_with_parameters(const char *,uint64_t,const char *const [],char **);
@protocol DeviceFactory
- (instancetype)initWithAcceleratorPort:(unsigned)port;
@end

int main(int argc,char **argv) {
    @autoreleasepool {
        if (argc!=5) return 2;
        NSBundle *bundle=[NSBundle bundleWithPath:@(argv[1])];
        Class kind=[bundle load] ? [bundle classNamed:@(argv[2])]:Nil;
        NSString *profile=[NSString stringWithContentsOfFile:@(argv[4]) encoding:NSUTF8StringEncoding error:nil];
        char *why=nullptr;
        if (!kind || !profile.length || sandbox_init_with_parameters(profile.UTF8String,0,nullptr,&why)) {
            fprintf(stderr,"FAIL set up: %s\n",why ? why:"");
            return 2;
        }
        const int page=getpagesize();
        id<MTLDevice> device=(id<MTLDevice>)[(id<DeviceFactory>)[kind alloc] initWithAcceleratorPort:0];
        NSError *error=nil;
        id<MTLLibrary> library=[device newLibraryWithURL:[NSURL fileURLWithPath:@(argv[3])] error:&error];
        auto *pd=[MTLRenderPipelineDescriptor new];
        pd.vertexFunction=[library newFunctionWithName:@"rect_vs"];
        pd.fragmentFunction=[library newFunctionWithName:@"flat_fs"];
        pd.colorAttachments[0].pixelFormat=MTLPixelFormatBGRA8Unorm;
        const bool pipeline=library && [device newRenderPipelineStateWithDescriptor:pd error:&error];
        // As a page reaches the display: drawn into a surface that another process shows.
        id<MTLCommandQueue> queue=[device newCommandQueue];
        auto *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:512 height:512 mipmapped:NO];
        td.usage=MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead;
        unsigned done=0;
        constexpr unsigned frames=60;
        for (unsigned i=0;i<frames;i++) @autoreleasepool {
            IOSurfaceRef surface=IOSurfaceCreate((__bridge CFDictionaryRef)@{(id)kIOSurfaceWidth:@512,(id)kIOSurfaceHeight:@512,(id)kIOSurfaceBytesPerElement:@4,
                (id)kIOSurfaceBytesPerRow:@2048,(id)kIOSurfacePixelFormat:@(0x42475241)});
            id<MTLTexture> page=surface ? [device newTextureWithDescriptor:td iosurface:surface plane:0]:nil;
            id<MTLCommandBuffer> cb=page ? [queue commandBuffer]:nil;
            auto *rp=[MTLRenderPassDescriptor renderPassDescriptor];
            rp.colorAttachments[0].texture=page;
            rp.colorAttachments[0].loadAction=MTLLoadActionClear;
            rp.colorAttachments[0].storeAction=MTLStoreActionStore;
            if (page) [[cb renderCommandEncoderWithDescriptor:rp] endEncoding];
            [cb commit];
            [cb waitUntilCompleted];
            done+=cb && cb.status==MTLCommandBufferStatusCompleted;
            if (surface) CFRelease(surface);
        }
        const bool good=[device.name hasPrefix:@"Adreno"] && pipeline && done==frames;
        printf("%s in WebKit's limits, page %d: %s, pipeline %d, %u of %u frames into surfaces\n",good ? "PASS":"FAIL",page,device.name.UTF8String ?: "no device",pipeline,done,frames);
        return !good;
    }
}
