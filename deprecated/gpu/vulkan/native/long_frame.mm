// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// rc24. A frame of a desktop with very many layers: one command buffer of Metal
// with PASSES render passes of DRAWS draws each, the panel's size, through the
// front end over the Adreno driver and the kernel's stand-in (kmd_host.cpp).
// Nothing is drawn. What it is for: how such a frame reaches the kernel
// (split_check.py), where Turnip gives at most 128 command buffers at a time.
// Measured on the Mac: each pass is one stream that sets up all it needs, so
// neither the driver of rc23 nor that of rc24 cuts inside one.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <cstdio>
#include <cstdlib>

@protocol DeviceFactory
- (id)initWithAcceleratorPort:(unsigned int)port;
@end

int main(int argc,char **argv) {
    @autoreleasepool {
        if (argc!=6) {fprintf(stderr,"usage: long_frame <bundle> <device class> <metallib> <passes> <draws>\n");return 2;}
        NSError *error=nil;
        NSBundle *bundle=[NSBundle bundleWithPath:@(argv[1])];
        Class kind=[bundle loadAndReturnError:&error] ? [bundle classNamed:@(argv[2])]:Nil;
        id<MTLDevice> device=kind ? (id<MTLDevice>)[(id<DeviceFactory>)[kind alloc] initWithAcceleratorPort:0]:nil;
        id<MTLLibrary> library=[device newLibraryWithURL:[NSURL fileURLWithPath:@(argv[3])] error:&error];
        const unsigned passes=unsigned(atoi(argv[4])),draws=unsigned(atoi(argv[5]));
        if (!library) {fprintf(stderr,"FAIL set up: %s\n",error.localizedDescription.UTF8String);return 1;}
        auto *pd=[MTLRenderPipelineDescriptor new];
        pd.vertexFunction=[library newFunctionWithName:@"rect_vs"];
        pd.fragmentFunction=[library newFunctionWithName:@"flat_fs"];
        pd.colorAttachments[0].pixelFormat=MTLPixelFormatBGRA8Unorm;
        pd.colorAttachments[0].blendingEnabled=YES;
        pd.colorAttachments[0].destinationRGBBlendFactor=MTLBlendFactorOneMinusSourceAlpha;
        id<MTLRenderPipelineState> pipeline=[device newRenderPipelineStateWithDescriptor:pd error:&error];
        const unsigned w=2880,h=1920;
        auto *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:w height:h mipmapped:NO];
        td.usage=MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead;
        td.storageMode=MTLStorageModePrivate;
        id<MTLTexture> target[2]={[device newTextureWithDescriptor:td],[device newTextureWithDescriptor:td]};
        id<MTLCommandQueue> queue=[device newCommandQueue];
        if (!pipeline || !target[0] || !target[1] || !queue) {fprintf(stderr,"FAIL set up\n");return 1;}
        // As `struct Draw` of shaders/scenes.metal.
        struct {float rect[4],size[2];int origin[2];float color[4];} d={{},{w,h},{},{.5f,.25f,.125f,.5f}};
        unsigned completed=0;
        for (unsigned frame=0;frame<3;frame++) {
            id<MTLCommandBuffer> cb=[queue commandBuffer];
            for (unsigned p=0;p<passes;p++) {
                auto *pass=[MTLRenderPassDescriptor renderPassDescriptor];
                pass.colorAttachments[0].texture=target[p&1];
                pass.colorAttachments[0].loadAction=p<2 ? MTLLoadActionClear:MTLLoadActionLoad;
                pass.colorAttachments[0].storeAction=MTLStoreActionStore;
                id<MTLRenderCommandEncoder> enc=[cb renderCommandEncoderWithDescriptor:pass];
                [enc setRenderPipelineState:pipeline];
                for (unsigned i=0;i<draws;i++) {
                    d.rect[0]=i*7%(w-300);d.rect[1]=i*13%(h-300);d.rect[2]=d.rect[0]+300;d.rect[3]=d.rect[1]+300;
                    [enc setVertexBytes:&d length:sizeof(d) atIndex:0];
                    [enc setFragmentBytes:&d length:sizeof(d) atIndex:0];
                    [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
                }
                [enc endEncoding];
            }
            [cb commit];
            [cb waitUntilCompleted];
            completed+=cb.status==MTLCommandBufferStatusCompleted;
        }
        printf("%s %u of 3 frames completed\n",completed==3 ? "PASS":"FAIL",completed);
        return completed!=3;
    }
}
