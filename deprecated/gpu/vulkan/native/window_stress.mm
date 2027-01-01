// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// rc24. Windows that open and close quickly, as on the Surface before rc22
// and rc23 froze: each has an IOSurface, a shadow of its own and a buffer.
// They are drawn like a compositor draws them, over a blurred copy of what is
// below, and all that a closed window had is let go right after the commit,
// while the GPU still works on up to three frames. Two threads commit, as
// WindowServer does. Over the kernel's stand-in with KMD_WATCH and KMD_GPU_US
// (kmd_watch.h): nothing that a submission reads may change or go before it ends.
#import <Foundation/Foundation.h>
#import <IOSurface/IOSurface.h>
#import <Metal/Metal.h>
#include <cstdio>
#include <cstdlib>
#include <vector>

@protocol DeviceFactory
- (id)initWithAcceleratorPort:(unsigned int)port;
@end

namespace {
struct Draw {float rect[4],size[2];int origin[2];float color[4];};      // shaders/scenes.metal
constexpr unsigned panelW=2880,panelH=1920;
id<MTLDevice> device;
struct Pipelines {id<MTLRenderPipelineState> flat,image,scaled;} pipelines;
id<MTLSamplerState> linear;

struct Window {
    id<MTLTexture> content,shadow;
    id<MTLBuffer> colors;
    IOSurfaceRef surface;
    unsigned x,y,w,h,left;
};
Window open(unsigned seed) {
    Window n{};
    n.w=200+seed*37%1100;n.h=150+seed*53%800;n.x=seed*71%(panelW-n.w);n.y=seed*29%(panelH-n.h);n.left=1+seed%7;
    NSDictionary *what=@{(id)kIOSurfaceWidth:@(n.w),(id)kIOSurfaceHeight:@(n.h),(id)kIOSurfaceBytesPerElement:@4,(id)kIOSurfacePixelFormat:@(uint32_t('BGRA'))};
    n.surface=IOSurfaceCreate((CFDictionaryRef)what);
    IOSurfaceLock(n.surface,0,nullptr);
    memset(IOSurfaceGetBaseAddress(n.surface),int(seed&255),IOSurfaceGetAllocSize(n.surface));
    IOSurfaceUnlock(n.surface,0,nullptr);
    auto *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:n.w height:n.h mipmapped:NO];
    td.usage=MTLTextureUsageShaderRead;
    n.content=[device newTextureWithDescriptor:td iosurface:n.surface plane:0];
    td.width=n.w/4;td.height=n.h/4;
    td.storageMode=MTLStorageModeShared;
    n.shadow=[device newTextureWithDescriptor:td];
    std::vector<uint32_t> texels(td.width*td.height,0x01010101u*(seed&127));
    [n.shadow replaceRegion:MTLRegionMake2D(0,0,td.width,td.height) mipmapLevel:0 withBytes:texels.data() bytesPerRow:td.width*4];
    n.colors=[device newBufferWithLength:4096+seed%3*65536 options:MTLResourceStorageModeShared];
    return n;
}
void draw(id<MTLRenderCommandEncoder> enc,id<MTLRenderPipelineState> how,id<MTLTexture> image,float x0,float y0,float x1,float y1,unsigned w,unsigned h,
          id<MTLBuffer> with=nil) {
    const Draw d={{x0,y0,x1,y1},{float(w),float(h)},{int(x0),int(y0)},{.5f,.5f,.5f,.5f}};
    [enc setRenderPipelineState:how];
    if (with) {
        *static_cast<Draw *>(with.contents)=d;
        [enc setVertexBuffer:with offset:0 atIndex:0];
        [enc setFragmentBuffer:with offset:0 atIndex:0];
    } else {
        [enc setVertexBytes:&d length:sizeof(d) atIndex:0];
        [enc setFragmentBytes:&d length:sizeof(d) atIndex:0];
    }
    if (image) [enc setFragmentTexture:image atIndex:0];
    [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
}
id<MTLRenderCommandEncoder> pass(id<MTLCommandBuffer> cb,id<MTLTexture> to,bool clear) {
    auto *pd=[MTLRenderPassDescriptor renderPassDescriptor];
    pd.colorAttachments[0].texture=to;
    pd.colorAttachments[0].loadAction=clear ? MTLLoadActionClear:MTLLoadActionLoad;
    pd.colorAttachments[0].storeAction=MTLStoreActionStore;
    id<MTLRenderCommandEncoder> enc=[cb renderCommandEncoderWithDescriptor:pd];
    [enc setFragmentSamplerState:linear atIndex:0];
    return enc;
}
unsigned run(unsigned frames,unsigned salt) {
    id<MTLCommandQueue> queue=[device newCommandQueue];
    auto *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:panelW height:panelH mipmapped:NO];
    td.usage=MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead;
    td.storageMode=MTLStorageModePrivate;
    id<MTLTexture> panel[3];
    for (auto &p:panel) p=[device newTextureWithDescriptor:td];
    dispatch_semaphore_t room=dispatch_semaphore_create(3);
    __block unsigned bad=0;
    std::vector<Window> windows;
    unsigned seed=salt;
    for (unsigned f=0;f<frames;f++) @autoreleasepool {
        dispatch_semaphore_wait(room,DISPATCH_TIME_FOREVER);
        for (unsigned i=0;i<1+f%3 && windows.size()<12;i++) windows.push_back(open(seed=seed*1103515245u+12345u));
        // As WindowServer's: the command buffer keeps what it was given, and nobody else does after a close.
        id<MTLCommandBuffer> cb=[queue commandBuffer];
        id<MTLTexture> to=panel[f%3];
        [pass(cb,to,true) endEncoding];
        for (auto &n:windows) {
            // What is below, made small in a texture that lives for this frame alone, then the window over it.
            td.width=n.w/2;td.height=n.h/2;
            id<MTLTexture> below=[device newTextureWithDescriptor:td];
            auto enc=pass(cb,below,true);
            draw(enc,pipelines.scaled,to,0,0,n.w/2,n.h/2,n.w/2,n.h/2);
            [enc endEncoding];
            enc=pass(cb,to,false);
            draw(enc,pipelines.scaled,below,n.x,n.y,n.x+n.w,n.y+n.h,panelW,panelH);
            draw(enc,pipelines.scaled,n.shadow,n.x,n.y,n.x+n.w,n.y+n.h,panelW,panelH);
            draw(enc,pipelines.image,n.content,n.x,n.y,n.x+n.w,n.y+n.h,panelW,panelH);
            if (n.left==1) draw(enc,pipelines.flat,nil,n.x,n.y,n.x+n.w,n.y+20,panelW,panelH,n.colors);
            [enc endEncoding];
        }
        td.width=panelW;td.height=panelH;
        [cb addCompletedHandler:^(id<MTLCommandBuffer> b) {
            if (b.status!=MTLCommandBufferStatusCompleted) ++bad;
            dispatch_semaphore_signal(room);
        }];
        [cb commit];
        // The close: everything of the window goes at once.
        for (size_t i=0;i<windows.size();) {
            if (--windows[i].left) {++i;continue;}
            CFRelease(windows[i].surface);
            windows.erase(windows.begin()+long(i));
        }
    }
    for (unsigned i=0;i<3;i++) dispatch_semaphore_wait(room,DISPATCH_TIME_FOREVER);
    for (unsigned i=0;i<3;i++) dispatch_semaphore_signal(room);
    for (auto &n:windows) CFRelease(n.surface);
    return bad;
}
}

int main(int argc,char **argv) {
    @autoreleasepool {
        if (argc!=5) {fprintf(stderr,"usage: window_stress <bundle> <device class> <metallib> <frames>\n");return 2;}
        NSError *error=nil;
        NSBundle *bundle=[NSBundle bundleWithPath:@(argv[1])];
        Class kind=[bundle loadAndReturnError:&error] ? [bundle classNamed:@(argv[2])]:Nil;
        device=kind ? (id<MTLDevice>)[(id<DeviceFactory>)[kind alloc] initWithAcceleratorPort:0]:nil;
        id<MTLLibrary> library=[device newLibraryWithURL:[NSURL fileURLWithPath:@(argv[3])] error:&error];
        const auto make=[&](NSString *fragment) {
            auto *pd=[MTLRenderPipelineDescriptor new];
            pd.vertexFunction=[library newFunctionWithName:@"rect_vs"];
            pd.fragmentFunction=[library newFunctionWithName:fragment];
            pd.colorAttachments[0].pixelFormat=MTLPixelFormatBGRA8Unorm;
            pd.colorAttachments[0].blendingEnabled=YES;
            pd.colorAttachments[0].destinationRGBBlendFactor=MTLBlendFactorOneMinusSourceAlpha;
            NSError *why=nil;
            return [device newRenderPipelineStateWithDescriptor:pd error:&why];
        };
        if (library) pipelines={make(@"flat_fs"),make(@"texel_fs"),make(@"scaled_fs")};
        auto *sd=[MTLSamplerDescriptor new];
        sd.minFilter=sd.magFilter=MTLSamplerMinMagFilterLinear;
        linear=[device newSamplerStateWithDescriptor:sd];
        if (!pipelines.flat || !pipelines.image || !pipelines.scaled || !linear) {fprintf(stderr,"FAIL set up: %s\n",error.localizedDescription.UTF8String);return 1;}
        const unsigned frames=unsigned(atoi(argv[4]));
        static unsigned bad[2];
        dispatch_apply(2,dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^(size_t i) {bad[i]=run(frames,unsigned(i)*7919+17);});
        printf("%s %u frames, %u not completed\n",bad[0]+bad[1] ? "FAIL":"PASS",2*frames,bad[0]+bad[1]);
        return bad[0]+bad[1]!=0;
    }
}
