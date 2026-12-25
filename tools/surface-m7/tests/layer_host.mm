// SPDX-License-Identifier: MIT
// The comparison uses the same Metal functions twice. The reference is
// rendered natively. Only the overlay pass runs through the AIR lowerer.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <IOSurface/IOSurface.h>
#include <vector>
#include <cassert>
#include <cstdio>
#include <unistd.h>
@protocol Factory
- (id)initWithAcceleratorPort:(unsigned)port;
@end
static id<MTLDevice> agx;
static NSString *layer;
static int calls=0,failAt=0;
static id<MTLRenderPipelineState> pipeline(id<MTLDevice> dev,id<MTLLibrary> lib,
            NSString *v,NSString *f,MTLVertexDescriptor *layout,bool over) {
    auto *d=[MTLRenderPipelineDescriptor new];
    d.vertexFunction=[lib newFunctionWithName:v];
    d.fragmentFunction=[lib newFunctionWithName:f];
    assert(d.vertexFunction && d.fragmentFunction);
    d.vertexDescriptor=layout;
    d.colorAttachments[0].pixelFormat=MTLPixelFormatBGRA8Unorm;
    if (over) {
        auto *a=d.colorAttachments[0];
        a.blendingEnabled=YES;
        a.destinationRGBBlendFactor=a.destinationAlphaBlendFactor=MTLBlendFactorOneMinusSourceAlpha;
        a.sourceRGBBlendFactor=a.sourceAlphaBlendFactor=MTLBlendFactorOne;
    }
    NSError *err=nil;
    auto ps=[dev newRenderPipelineStateWithDescriptor:d error:&err];
    if (!ps) NSLog(@"%@",err);
    assert(ps);return ps;
}
static id<MTLTexture> make(id<MTLDevice> d,unsigned w,unsigned h) {
    auto *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:w height:h mipmapped:NO];
    td.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget;td.storageMode=MTLStorageModeShared;
    auto t=[d newTextureWithDescriptor:td];assert(t);return t;
}
static id<MTLTexture> sharedTexture(id<MTLDevice> d,unsigned w,unsigned h) {
    NSDictionary *attrs=@{(__bridge NSString *)kIOSurfaceWidth:@(w),
        (__bridge NSString *)kIOSurfaceHeight:@(h), (__bridge NSString *)kIOSurfaceBytesPerElement:@4,
        (__bridge NSString *)kIOSurfaceBytesPerRow:@(w*4), (__bridge NSString *)kIOSurfacePixelFormat:@(0x42475241)};
    auto io=IOSurfaceCreate((__bridge CFDictionaryRef)attrs);
    assert(io);
    auto *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:w height:h mipmapped:NO];
    td.usage=MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead;
    td.storageMode=MTLStorageModeShared;
    auto t=[d newTextureWithDescriptor:td iosurface:io plane:0];
    CFRelease(io);assert(t);return t;
}
extern "C" int hostRender(uint64_t *args,void *bytes,size_t len,void *out,size_t n) {
    ++calls;if (failAt==calls) return 1;
    size_t texels=args[1]*args[2]*4;
    assert(n==11520*args[0] && len==4096+texels+n);
    auto dst=make(agx,2880,1920);
    auto range=MTLRegionMake2D(0,0,2880,args[0]);
    [dst replaceRegion:range mipmapLevel:0 withBytes:(char*)bytes+4096+texels bytesPerRow:11520];
    auto *pass=[MTLRenderPassDescriptor new];
    pass.colorAttachments[0].texture=dst;
    pass.colorAttachments[0].loadAction=MTLLoadActionLoad;
    pass.colorAttachments[0].storeAction=MTLStoreActionStore;
    auto lib=[agx newLibraryWithSource:layer options:nil error:nil];
    auto ps=pipeline(agx,lib,@"vs",@"fs",nil,args[3]);
    auto params=[agx newBufferWithBytes:bytes length:4096 options:MTLResourceStorageModeShared];
    auto pix=[agx newBufferWithBytes:(char*)bytes+4096 length:texels options:MTLResourceStorageModeShared];
    auto cb=[[agx newCommandQueue] commandBuffer];
    auto enc=[cb renderCommandEncoderWithDescriptor:pass];
    [enc setRenderPipelineState:ps];
    [enc setVertexBuffer:params offset:0 atIndex:0];[enc setFragmentBuffer:params offset:0 atIndex:0];
    [enc setFragmentBuffer:pix offset:0 atIndex:1];
    [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6];[enc endEncoding];
    [cb commit];[cb waitUntilCompleted];assert(cb.status==MTLCommandBufferStatusCompleted);
    [dst getBytes:out bytesPerRow:11520 fromRegion:range mipmapLevel:0];return 0;
}
static std::vector<unsigned> run(id<MTLDevice> d,int mode,bool twice,bool shared) {
    bool sys=mode>=2,texture=mode>=3;
    const unsigned w=96,h=64;
    NSError *error=nil;
    id<MTLLibrary> lib=nil;
    if (sys) {
        auto *url=[NSURL fileURLWithPath:@"/System/Library/PrivateFrameworks/SkyLight.framework/Versions/A/Resources/SkyLightShaders.air64.metallib"];
        NSData *data=[NSData dataWithContentsOfURL:url];
        auto stream=dispatch_data_create(data.bytes,data.length,dispatch_get_main_queue(),^{(void)data;});
        lib=[d newLibraryWithData:stream error:&error];
    } else {
        NSString *msl=@"#include <metal_stdlib>\nusing namespace metal;\n"
          "vertex float4 positionForApp(uint idx [[vertex_id]], device const float2 *v [[buffer(3)]]) {return float4(v[idx],0,1);}\n"
          "fragment float4 shaded(constant float4 &c [[buffer(2)]]) {return c*float4(0.5,1,0.25,1)+float4(0,0.125,0,0);}\n"
          "fragment float4 nonlinear(constant float4 &c [[buffer(2)]]) {return sin(c);}\n";
        lib=[d newLibraryWithSource:msl options:nil error:&error];
    }
    if (!lib) NSLog(@"%@",error);
    assert(lib);
    auto *desc=sys ? [MTLVertexDescriptor vertexDescriptor]:nil;
    if (sys) {
        desc.attributes[0].format=texture ? MTLVertexFormatFloat2:MTLVertexFormatFloat4;
        desc.attributes[1].format=MTLVertexFormatFloat2;
        desc.attributes[0].bufferIndex=desc.attributes[1].bufferIndex=0;
        desc.attributes[1].offset=texture ? 8:16;
        desc.layouts[0].stride=texture ? 16:24;
    }
    auto state=pipeline(d,lib,sys ? (texture ? @"SimpleVertex":@"SimpleColorVertex"):@"positionForApp",
         sys ? (texture ? (mode==4 ? @"SimpleTextureTintFragment":@"SimpleTextureFragment"):@"SimpleColorFragment"):
              (mode==1 ? @"nonlinear":@"shaded"),desc,mode==2);
    auto dst=shared ? sharedTexture(d,w,h):make(d,w,h);
    auto *p=[MTLRenderPassDescriptor new];
    p.colorAttachments[0].texture=dst;
    p.colorAttachments[0].loadAction=MTLLoadActionClear;
    p.colorAttachments[0].clearColor=MTLClearColorMake(.125,.5,.25,1);
    p.colorAttachments[0].storeAction=MTLStoreActionStore;
    auto queue=[d newCommandQueue];
    auto cb=[queue commandBuffer];
    auto enc=[cb renderCommandEncoderWithDescriptor:p];assert(enc);
    if (shared) {
        [enc setCullMode:MTLCullModeNone];
        [enc setTriangleFillMode:MTLTriangleFillModeFill];
        [enc setFrontFacingWinding:MTLWindingCounterClockwise];
        [enc setDepthStencilState:nil];
    }
    [enc setRenderPipelineState:state];
    float f[]={.25f,.25f,.75f,.5f,1,0,0,0};
    if (sys) {
        float mat[16]={2.f/w,0,0,0,0,-2.f/h,0,0,0,0,1,0,-1,1,0,1};
        [enc setVertexBytes:mat length:sizeof mat atIndex:1];
        if (texture) {
            float k=mode==4 ? 8:1;
            float v[]={8,4,0,0,88,4,k,0,8,60,0,k,88,60,k,k};
            [enc setVertexBytes:v length:sizeof v atIndex:0];
            auto src=make(d,8,8);
            unsigned a[64];for(unsigned i=0;i<64;i++)a[i]=0xff002040u+i*0x030201;
            [src replaceRegion:MTLRegionMake2D(0,0,8,8) mipmapLevel:0 withBytes:a bytesPerRow:32];
            if (shared) {
                id<MTLTexture> textures[]={src};
                [enc setFragmentTextures:textures withRange:NSMakeRange(0,1)];
            } else [enc setFragmentTexture:src atIndex:0];
            if (mode==4) [enc setFragmentBytes:f length:sizeof f atIndex:0];
            else {
                auto *s=[MTLSamplerDescriptor new];s.minFilter=s.magFilter=MTLSamplerMinMagFilterLinear;
                id<MTLSamplerState> samplers[]={[d newSamplerStateWithDescriptor:s]};
                if (shared) [enc setFragmentSamplerStates:samplers withRange:NSMakeRange(0,1)];
                else [enc setFragmentSamplerState:samplers[0] atIndex:0];
            }
        } else {
            float v[]={.5,0,0,.5,8,4,0,.5,0,.5,88,4,0,0,.5,.5,8,60,.5,.5,.5,.5,88,60};
            [enc setVertexBytes:v length:sizeof v atIndex:0];
        }
    } else {
        float v[]={-.75f,-.75f,.75f,-.75f,-.75f,.75f,.75f,.75f};
        auto vb=[d newBufferWithBytes:v length:sizeof v options:MTLResourceStorageModeShared];
        [enc setVertexBuffer:vb offset:0 atIndex:3];
        [enc setFragmentBytes:f length:16 atIndex:2];
    }
    uint16_t ix[]={0,1,2,2,1,3};
    auto ib=[d newBufferWithBytes:ix length:sizeof ix options:MTLResourceStorageModeShared];
    for (int i=0;i<(twice ? 2:1);i++) {
        if (i) {f[0]=.875;[enc setFragmentBytes:f length:16 atIndex:2];}
        [enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:6 indexType:MTLIndexTypeUInt16 indexBuffer:ib indexBufferOffset:0];
    }
    [enc endEncoding];[cb commit];[cb waitUntilCompleted];assert(cb.status==MTLCommandBufferStatusCompleted);
    std::vector<unsigned> px(w*h);[dst getBytes:px.data() bytesPerRow:w*4 fromRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0];
    usleep(30000);
    if (shared) {
        auto io=dst.iosurface;
        assert(io && IOSurfaceLock(io,kIOSurfaceLockReadOnly,nullptr)==kIOReturnSuccess);
        assert(!memcmp(px.data(),IOSurfaceGetBaseAddress(io),w*h*4));
        IOSurfaceUnlock(io,kIOSurfaceLockReadOnly,nullptr);
    }
    return px;
}
int main(int argc,char **argv) {
    @autoreleasepool {
        assert(argc==3);agx=MTLCreateSystemDefaultDevice();assert(agx);
        layer=[NSString stringWithContentsOfFile:@(argv[2]) encoding:NSUTF8StringEncoding error:nil];
        auto *bundle=[NSBundle bundleWithPath:@(argv[1])];assert([bundle load]);
        id<MTLDevice> overlay=(id<MTLDevice>)[(id<Factory>)[[bundle principalClass] alloc] initWithAcceleratorPort:0];
        assert(overlay);
        for(int mode: {0,1,2,3,4,5,6,7}) @autoreleasepool {
            calls=0;failAt=mode==5 ? 2:0;
            int shader=mode==5 ? 0:mode>=6 ? mode-4:mode;
            auto a=run(agx,shader,mode==5,mode>=6), b=run(overlay,shader,mode==5,mode>=6);
            unsigned wrong=0,peak=0;
            for(unsigned i=0;i<a.size();i++) for(unsigned shift=0;shift<32;shift+=8) {
                unsigned err=abs(int((a[i]>>shift)&255)-int((b[i]>>shift)&255));
                if (err>1) wrong++;
                peak=std::max(peak,err);
            }
            fprintf(stderr,"AIR comparison mode %d host submissions %u unexpected channels %u peak %u\n",mode,calls,wrong,peak);
            assert(!wrong && calls==(mode==1 ? 0:mode==5 ? 2:1));
        }
    }
}
