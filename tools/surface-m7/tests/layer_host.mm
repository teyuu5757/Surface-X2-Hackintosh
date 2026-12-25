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
static NSString *layer,*skyLibrary;
static int calls=0,failAt=0;
static id<MTLRenderPipelineState> pipeline(id<MTLDevice> dev,id<MTLLibrary> lib,
            NSString *v,NSString *f,MTLVertexDescriptor *layout,bool over,int variant=0,int layoutCase=0,
            MTLPixelFormat fmt=MTLPixelFormatBGRA8Unorm,id<MTLLibrary> fragments=nil) {
    auto *d=[MTLRenderPipelineDescriptor new];
    NSError *e=nil;
    auto *flags=[MTLFunctionConstantValues new];
    auto *inputs=[MTLFunctionConstantValues new];
    if (variant==8 || variant==9) {
        bool off=false;
        [inputs setConstantValue:&off type:MTLDataTypeBool atIndex:8];
        for (unsigned i=0;i<18;i++) if (i<12 || i>=16) {
            bool on=variant==9 && i==1;
            [flags setConstantValue:&on type:MTLDataTypeBool atIndex:i];
        }
    } else if (variant==10 || variant==11) {
        bool invert=variant==11;
        [flags setConstantValue:&invert type:MTLDataTypeBool atIndex:3];
    }
    d.vertexFunction=(variant==8 || variant==9) ? [lib newFunctionWithName:v constantValues:inputs error:&e]:
        [lib newFunctionWithName:v];
    if (fragments) lib=fragments;
    d.fragmentFunction=variant ? [lib newFunctionWithName:f constantValues:flags error:&e]:
        [lib newFunctionWithName:f];
    if (e) NSLog(@"%@",e);
    assert(d.vertexFunction && d.fragmentFunction);
    d.vertexDescriptor=layout;
    d.colorAttachments[0].pixelFormat=fmt;
    if (layoutCase==14 || layoutCase==20 || layoutCase==21)
        d.colorAttachments[1].pixelFormat=MTLPixelFormatBGRA8Unorm;
    if (layoutCase==15 || layoutCase==17 || layoutCase==21)
        d.depthAttachmentPixelFormat=MTLPixelFormatDepth32Float;
    if (layoutCase==16 || layoutCase==21)
        d.colorAttachments[0].writeMask=MTLColorWriteMaskRed|MTLColorWriteMaskAlpha;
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
static id<MTLTexture> make(id<MTLDevice> d,unsigned w,unsigned h,MTLPixelFormat fmt=MTLPixelFormatBGRA8Unorm) {
    auto *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:fmt width:w height:h mipmapped:NO];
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
    size_t texels=args[1]*args[2]*(args[3]&4 ? 8:4);
    assert(n==11520*args[0] && len==4096+texels+n);
    bool fp=args[3]&2;
    assert(args[3]<=7 && (!fp || !(args[0]&1)));
    auto fmt=fp ? MTLPixelFormatRGBA16Float:MTLPixelFormatBGRA8Unorm;
    auto dst=make(agx,2880,fp ? 960:1920,fmt);
    unsigned pitch=fp ? 23040:11520;
    auto range=MTLRegionMake2D(0,0,2880,fp ? args[0]/2:args[0]);
    [dst replaceRegion:range mipmapLevel:0 withBytes:(char*)bytes+4096+texels bytesPerRow:pitch];
    auto *pass=[MTLRenderPassDescriptor new];
    pass.colorAttachments[0].texture=dst;
    pass.colorAttachments[0].loadAction=MTLLoadActionLoad;
    pass.colorAttachments[0].storeAction=MTLStoreActionStore;
    auto lib=[agx newLibraryWithSource:layer options:nil error:nil];
    auto ps=pipeline(agx,lib,@"vs",@"fs",nil,args[3]&1,0,0,fmt);
    auto params=[agx newBufferWithBytes:bytes length:4096 options:MTLResourceStorageModeShared];
    auto pix=[agx newBufferWithBytes:(char*)bytes+4096 length:texels options:MTLResourceStorageModeShared];
    auto cb=[[agx newCommandQueue] commandBuffer];
    auto enc=[cb renderCommandEncoderWithDescriptor:pass];
    [enc setRenderPipelineState:ps];
    [enc setVertexBuffer:params offset:0 atIndex:0];[enc setFragmentBuffer:params offset:0 atIndex:0];
    [enc setFragmentBuffer:pix offset:0 atIndex:1];
    [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6];[enc endEncoding];
    [cb commit];[cb waitUntilCompleted];assert(cb.status==MTLCommandBufferStatusCompleted);
    [dst getBytes:out bytesPerRow:pitch fromRegion:range mipmapLevel:0];return 0;
}
static std::vector<unsigned> run(id<MTLDevice> d,int mode,bool twice,bool shared) {
    // Exercise real extra colour and depth slots on the same SkyLight
    // shader pair, including a partial-mask store into an IOSurface.
    const int layoutCase=mode;
    if (mode==14 || mode==20 || mode==21 || mode>=29) mode=3;
    bool sys=mode>=2 && mode<10,texture=sys && mode>=3,uber=mode==8 || mode==9;
    const unsigned w=96,h=64;
    NSError *error=nil;
    id<MTLLibrary> lib=nil;
    if (sys) {
        auto *url=[NSURL fileURLWithPath:skyLibrary];
        NSData *data=[NSData dataWithContentsOfURL:url];
        auto stream=dispatch_data_create(data.bytes,data.length,dispatch_get_main_queue(),^{(void)data;});
        lib=[d newLibraryWithData:stream error:&error];
    } else {
        NSString *msl=@"#include <metal_stdlib>\nusing namespace metal;\n"
          "vertex float4 positionForApp(uint idx [[vertex_id]], device const float2 *v [[buffer(3)]]) {return float4(v[idx],0,1);}\n"
          "fragment float4 shaded(constant float4 &c [[buffer(2)]]) {return c*float4(0.5,1,0.25,1)+float4(0,0.125,0,0);}\n"
          "constant bool shiftTone [[function_constant(3)]];\n"
          "fragment float4 specialized(constant float4 &c [[buffer(2)]]) {return shiftTone ? c*0.5f:c;}\n"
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
    auto state=pipeline(d,lib,uber ? @"UberCompositeVertex":sys ? (texture ? @"SimpleVertex":@"SimpleColorVertex"):@"positionForApp",
         uber ? @"UberCompositeFragment":sys ? (texture ? (mode==4 ? @"SimpleTextureTintFragment":@"SimpleTextureFragment"):@"SimpleColorFragment"):
              (mode==1 ? @"nonlinear":mode==10 || mode==11 ? @"specialized":@"shaded"),
         desc,mode==2,mode>=8 && mode<=11 ? mode:0,layoutCase);
    auto dst=shared ? sharedTexture(d,w,h):make(d,w,h);
    auto *p=[MTLRenderPassDescriptor new];
    p.colorAttachments[0].texture=dst;
    p.colorAttachments[0].loadAction=MTLLoadActionClear;
    p.colorAttachments[0].clearColor=MTLClearColorMake(.125,.5,.25,1);
    p.colorAttachments[0].storeAction=MTLStoreActionStore;
    if (layoutCase==14 || layoutCase==20 || layoutCase==21) {
        auto *slot=p.colorAttachments[1];
        slot.texture=make(d,w,h);
        slot.loadAction=MTLLoadActionClear;
        slot.clearColor=MTLClearColorMake(0,1,0,1);
        slot.storeAction=layoutCase==20 ? MTLStoreActionStore:MTLStoreActionDontCare;
    }
    if (layoutCase==15 || layoutCase==17 || layoutCase==21) {
        auto *depth=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float
                          width:w height:h mipmapped:NO];
        depth.usage=MTLTextureUsageRenderTarget;depth.storageMode=MTLStorageModePrivate;
        p.depthAttachment.texture=[d newTextureWithDescriptor:depth];
        assert(p.depthAttachment.texture);
        p.depthAttachment.loadAction=MTLLoadActionClear;
        p.depthAttachment.clearDepth=1;
        p.depthAttachment.storeAction=MTLStoreActionDontCare;
    }
    auto queue=[d newCommandQueue];
    auto cb=[queue commandBuffer];
    auto enc=[cb renderCommandEncoderWithDescriptor:p];assert(enc);
    if (shared) {
        [enc setCullMode:MTLCullModeNone];
        [enc setTriangleFillMode:MTLTriangleFillModeFill];
        [enc setFrontFacingWinding:MTLWindingCounterClockwise];
        [enc setDepthStencilState:nil];
    }
    if (p.depthAttachment.texture) {
        auto *ds=[MTLDepthStencilDescriptor new];
        ds.depthCompareFunction=layoutCase==17 ? MTLCompareFunctionNever:MTLCompareFunctionAlways;
        auto s=[d newDepthStencilStateWithDescriptor:ds];assert(s);
        [enc setDepthStencilState:s];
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
            auto fmt=layoutCase==29 ? MTLPixelFormatR8Unorm:layoutCase==30 ? MTLPixelFormatRG8Unorm:
                layoutCase==31 ? MTLPixelFormatRGBA16Float:MTLPixelFormatBGRA8Unorm;
            auto src=make(d,8,8,fmt);
            unsigned a[64];for(unsigned i=0;i<64;i++)a[i]=0xff002040u+i*0x030201;
            _Float16 values[64][4];
            for (unsigned i=0;i<64;i++) {
                values[i][0]=i/32.f-.25f;values[i][1]=.625f;values[i][2]=.25f;values[i][3]=1;
            }
            unsigned row=layoutCase==31 ? 64:layoutCase==30 ? 16:layoutCase==29 ? 8:32;
            const void *image=layoutCase==31 ? (const void*)values:(const void*)a;
            [src replaceRegion:MTLRegionMake2D(0,0,8,8) mipmapLevel:0 withBytes:image bytesPerRow:row];
            if (shared) {
                id<MTLTexture> textures[]={src};
                [enc setFragmentTextures:textures withRange:NSMakeRange(0,1)];
            } else [enc setFragmentTexture:src atIndex:0];
            if (uber) [enc setFragmentBytes:f length:sizeof f atIndex:0];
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
    uint16_t ix[]={0,1,2,2,1,3,0,1,2,2,1,3};
    auto ib=[d newBufferWithBytes:ix length:sizeof ix options:MTLResourceStorageModeShared];
    for (int i=0;i<(twice ? 2:1);i++) {
        if (i) {f[0]=.875;[enc setFragmentBytes:f length:16 atIndex:2];}
        if (layoutCase==32) {
            uint16_t strip[]={0,1,2,3,3};
            auto vb=[d newBufferWithBytes:strip length:sizeof strip options:MTLResourceStorageModeShared];
            [enc drawIndexedPrimitives:MTLPrimitiveTypeTriangleStrip indexCount:5 indexType:MTLIndexTypeUInt16 indexBuffer:vb indexBufferOffset:0];
        } else [enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:(mode==12 ? 12:6) indexType:MTLIndexTypeUInt16 indexBuffer:ib indexBufferOffset:0];
    }
    [enc endEncoding];
    if (mode==18 || mode==19) {
        p.colorAttachments[0].loadAction=MTLLoadActionLoad;
        auto later=[cb renderCommandEncoderWithDescriptor:p];
        [later setRenderPipelineState:state];
        float points[]={-.5f,-.5f,.5f,-.5f,-.5f,.5f,.5f,.5f};
        [later setVertexBytes:points length:sizeof points atIndex:3];
        f[0]=.875f;
        [later setFragmentBytes:f length:16 atIndex:2];
        [later drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:6 indexType:MTLIndexTypeUInt16
                         indexBuffer:ib indexBufferOffset:0];
        [later endEncoding];
    }
    [cb commit];[cb waitUntilCompleted];assert(cb.status==MTLCommandBufferStatusCompleted);
    if (layoutCase==20) {
        unsigned colour=0;
        [p.colorAttachments[1].texture getBytes:&colour bytesPerRow:4
            fromRegion:MTLRegionMake2D(0,0,1,1) mipmapLevel:0];
        assert(colour==0xff00ff00);
    }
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

// Test the actual GPU data ABI against an independent Metal pipeline. Use
// nontrivial FP16 values on both sides of the private target boundary.
static std::vector<unsigned char> formats(id<MTLDevice> d,int mode) {
    auto fmt=mode==22 ? MTLPixelFormatR8Unorm:mode==23 ? MTLPixelFormatRG8Unorm:
        mode==28 ? MTLPixelFormatRGBA8Unorm:MTLPixelFormatRGBA16Float;
    unsigned cpp=mode==22 ? 1:mode==23 ? 2:mode==28 ? 4:8;
    const unsigned w=64,h=cpp==8 ? 981:64;
    NSError *error=nil;
    NSString *src=@"#include <metal_stdlib>\nusing namespace metal;\n"
        "struct O {float4 p [[position]]; float4 c; float2 uv;};\n"
        "struct A {float2 p [[attribute(0)]];float4 c [[attribute(1)]];};\n"
        "vertex O appVS(A a [[stage_in]]) {return {float4(a.p,0,1),a.c,a.p};}\n"
        "fragment float4 appFS(O v [[stage_in]], constant float4 &k [[buffer(0)]]) {return v.c*k;}\n"
        "fragment float appR(O v [[stage_in]]) {return v.c.r;}\n"
        "fragment float2 appRG(O v [[stage_in]]) {return v.c.rg;}\n";
    auto lib=[d newLibraryWithSource:src options:nil error:&error];assert(lib);
    auto *layout=[MTLVertexDescriptor vertexDescriptor];
    layout.attributes[0].format=MTLVertexFormatHalf2;
    layout.attributes[1].format=MTLVertexFormatUChar4Normalized;
    layout.attributes[1].offset=4;
    layout.layouts[0].stride=8;
    auto ps=pipeline(d,lib,@"appVS",mode==22 ? @"appR":mode==23 ? @"appRG":@"appFS",
                     layout,mode==25,0,mode==26 ? 16:0,fmt);
    auto dst=make(d,w,h,fmt);
    auto *pass=[MTLRenderPassDescriptor new];
    auto *a=pass.colorAttachments[0];
    a.texture=dst;
    a.loadAction=MTLLoadActionClear;
    a.clearColor=MTLClearColorMake(.25,.5,.125,1);
    a.storeAction=MTLStoreActionStore;
    auto cb=[[d newCommandQueue] commandBuffer];
    auto enc=[cb renderCommandEncoderWithDescriptor:pass];
    [enc setRenderPipelineState:ps];
    struct V {_Float16 x,y;unsigned color;};
    const V v[]={{-1,-1,0xff00ffff},{1,-1,0xff00ffff},{-1,1,0xff00ffff},{1,1,0xff00ffff}};
    [enc setVertexBytes:v length:sizeof v atIndex:0];
    float values[]={1.75f,-.5f,.25f,.5f};
    if (cpp>=4) [enc setFragmentBytes:values length:sizeof values atIndex:0];
    [enc setScissorRect:MTLScissorRect{2,3,w-6,h-8}];
    [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    [enc endEncoding];[cb commit];[cb waitUntilCompleted];assert(cb.status==MTLCommandBufferStatusCompleted);
    std::vector<unsigned char> px(w*h*cpp);
    [dst getBytes:px.data() bytesPerRow:w*cpp fromRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0];
    if (cpp==8) for (int y:{959,960}) {
        _Float16 c[4];memcpy(c,px.data()+(w*y+4)*8,8);
        assert(c[0]>1 && (mode==26 ? c[1]==.5:c[1]<0));
    }
    return px;
}
// Real system AIR, linked by the shared color interface. This pair is
// deliberately assembled for testing. It is not a captured desktop PSO.
static std::vector<unsigned> systemPair(id<MTLDevice> dev,NSString *path) {
    auto load=[&](NSString *file) {
        NSData *data=[NSData dataWithContentsOfFile:file];assert(data);
        auto stream=dispatch_data_create(data.bytes,data.length,dispatch_get_main_queue(),^{(void)data;});
        NSError *error=nil;
        auto lib=[dev newLibraryWithData:stream error:&error];
        if (!lib) NSLog(@"%@",error);
        assert(lib);return lib;
    };
    auto vs=load(path),fs=load(skyLibrary);
    auto *desc=[MTLVertexDescriptor vertexDescriptor];
    for (unsigned i:{0,1,3}) {
        desc.attributes[i].format=i==1 ? MTLVertexFormatFloat2:MTLVertexFormatFloat4;
        desc.attributes[i].offset=i==3 ? 16:0;
        desc.attributes[i].bufferIndex=0;
    }
    desc.layouts[0].stride=32;
    auto ps=pipeline(dev,vs,@"std_vert0_lpf",@"SimpleColorFragment",desc,false,0,0,
                     MTLPixelFormatBGRA8Unorm,fs);
    auto dst=make(dev,64,64);
    auto *pass=[MTLRenderPassDescriptor new];
    pass.colorAttachments[0].texture=dst;
    pass.colorAttachments[0].loadAction=MTLLoadActionClear;
    pass.colorAttachments[0].storeAction=MTLStoreActionStore;
    auto cb=[[dev newCommandQueue] commandBuffer];
    auto enc=[cb renderCommandEncoderWithDescriptor:pass];
    [enc setRenderPipelineState:ps];
    float mat[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    float v[]={-1,-1,0,1,1,0,0,1, 1,-1,0,1,1,0,0,1,
               -1,1,0,1,1,0,0,1, 1,1,0,1,1,0,0,1};
    [enc setVertexBytes:v length:sizeof v atIndex:0];
    [enc setVertexBytes:mat length:sizeof mat atIndex:2];
    [enc setVertexBytes:mat length:16 atIndex:3];
    [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    [enc endEncoding];[cb commit];[cb waitUntilCompleted];assert(cb.status==MTLCommandBufferStatusCompleted);
    std::vector<unsigned> out(64*64);
    [dst getBytes:out.data() bytesPerRow:256 fromRegion:MTLRegionMake2D(0,0,64,64) mipmapLevel:0];
    return out;
}
int main(int argc,char **argv) {
    @autoreleasepool {
        assert(argc>=3 && argc<=5);agx=MTLCreateSystemDefaultDevice();assert(agx);
        layer=[NSString stringWithContentsOfFile:@(argv[2]) encoding:NSUTF8StringEncoding error:nil];
        skyLibrary=argc>3 ? @(argv[3]):@"/System/Library/PrivateFrameworks/SkyLight.framework/Versions/A/Resources/SkyLightShaders.air64.metallib";
        auto *bundle=[NSBundle bundleWithPath:@(argv[1])];assert([bundle load]);
        id<MTLDevice> overlay=(id<MTLDevice>)[(id<Factory>)[[bundle principalClass] alloc] initWithAcceleratorPort:0];
        assert(overlay);
        if (argc==5) @autoreleasepool {
            calls=0;
            auto a=systemPair(agx,@(argv[4])),b=systemPair(overlay,@(argv[4]));
            assert(a==b && a==std::vector<unsigned>(4096,0xffff0000) && calls==1);
            fprintf(stderr,"PASS QuartzCore AIR + SkyLight 4096 pixels, one submission\n");
        }
        for(int mode=22;mode<=28;mode++) @autoreleasepool {
            calls=0;failAt=mode==27 ? 2:0;
            auto a=formats(agx,mode),b=formats(overlay,mode);
            unsigned wrong=0;
            for(size_t i=0;i<a.size();i++) if (a[i]!=b[i]) wrong++;
            fprintf(stderr,"format comparison mode %d host submissions %d different bytes %u\n",mode,calls,wrong);
            assert(!wrong && calls==(mode<24 || mode==28 ? 1:2));
        }
        for(int mode=0;mode<=32;mode++) @autoreleasepool {
            if (mode>=22 && mode<=28) continue;
            calls=0;failAt=mode==5 || mode==13 || mode==19 ? 2:0;
            int shader=mode==5 ? 0:mode==6 || mode==7 ? mode-4:mode==13 ? 12:mode;
            auto a=run(agx,shader,mode==5,mode>=6), b=run(overlay,shader,mode==5,mode>=6);
            unsigned wrong=0,peak=0;
            for(unsigned i=0;i<a.size();i++) for(unsigned shift=0;shift<32;shift+=8) {
                unsigned err=abs(int((a[i]>>shift)&255)-int((b[i]>>shift)&255));
                if (err>1) wrong++;
                peak=std::max(peak,err);
            }
            fprintf(stderr,"AIR comparison mode %d host submissions %u unexpected channels %u peak %u\n",mode,calls,wrong,peak);
            const int expected=mode==1 || mode==17 || mode==20 ? 0:
                mode==5 || mode==12 || mode==13 || mode==18 || mode==19 || mode==32 ? 2:1;
            assert(!wrong && calls==expected);
        }
    }
}
