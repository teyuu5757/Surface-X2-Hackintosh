// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The comparison uses the same Metal functions twice. The reference is
// rendered natively. Only the overlay pass runs through the AIR lowerer.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <IOSurface/IOSurface.h>
#include "../../drivers/gpu/MetalBridge.h"
#include <vector>
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <unistd.h>
@protocol Factory
- (id)initWithAcceleratorPort:(unsigned)port;
@end
static id<MTLDevice> agx;
static NSString *layer,*program,*skyLibrary;
static int calls=0,programs=0,failAt=0,transfers=0,failTransfer=0;
static size_t destinationBytes;
// Selector 19 carries these exact 16-bit fields to the drag report.
static unsigned firstReason,firstPipeline,dependencyBits,trackingLost,queueRecord[6],inputKinds,costs[20];
extern "C" void hostCost(const unsigned *fields) {
    memcpy(costs,fields,sizeof costs);
    trackingLost=fields[13]>>12;inputKinds=fields[17]>>12;dependencyBits=fields[15];firstReason=fields[16];firstPipeline=fields[19];
}
static unsigned routes[32]{};
static std::atomic<unsigned> routeAudit[32]{};
extern "C" void hostAudit(unsigned i,unsigned n) {assert(i<32);routeAudit[i].fetch_add(n);}
static std::atomic<unsigned> passStats[32]{};
extern "C" void hostPass(unsigned i,unsigned n) {assert(i<32);passStats[i].fetch_add(n);}
static std::atomic<unsigned> stores[32]{};
extern "C" void hostStore(unsigned i,unsigned n) {assert(i<32);stores[i].fetch_add(n);}
static std::atomic<unsigned> stats[32]{};
extern "C" void hostExec(unsigned k,unsigned count) {assert(k<32);stats[k].fetch_add(count);}
static int fault=0;
extern "C" int hostFault() {return fault;}
// Every ordered store of a finished pass. Bit N of STOREFAULT fails that one.
static std::atomic<unsigned> encodedStores{0};
static std::atomic<size_t> encodedBytes{0};
static unsigned storeFault=0;
extern "C" bool hostStored(size_t bytes) {
    const unsigned n=++encodedStores;
    encodedBytes+=bytes;
    return fault!=4 && (n>32 || !(storeFault>>(n-1)&1));
}
extern "C" void hostPath(unsigned i) {assert(i<32);++routes[i];}
extern "C" bool hostBlit(const void *src,void *dst,size_t n,unsigned value) {
    if (++transfers==failTransfer) return false;
    if (src) memcpy(dst,src,n);
    else memset(dst,value,n);
    return true;
}
static id<MTLRenderPipelineState> pipeline(id<MTLDevice> dev,id<MTLLibrary> lib,
            NSString *v,NSString *f,MTLVertexDescriptor *layout,bool over,int variant=0,int layoutCase=0,
            MTLPixelFormat fmt=MTLPixelFormatBGRA8Unorm,id<MTLLibrary> fragments=nil) {
    auto *d=[MTLRenderPipelineDescriptor new];
    NSError *e=nil;
    auto *flags=[MTLFunctionConstantValues new];
    auto *inputs=[MTLFunctionConstantValues new];
    if (variant==169 || variant==170) {
        for (unsigned i=0;i<4;i++) {
            bool on=variant==170 && i==0;
            [flags setConstantValue:&on type:MTLDataTypeBool atIndex:i];
        }
    } else if (variant==8 || variant==9) {
        bool off=false;
        [inputs setConstantValue:&off type:MTLDataTypeBool atIndex:8];
        for (unsigned i=0;i<18;i++) if (i<12 || i>=16) {
            bool on=variant==9 && i==1;
            [flags setConstantValue:&on type:MTLDataTypeBool atIndex:i];
        }
    } else if (variant==51) {
        uint32_t pick[4]={3,2,7,1};
        [flags setConstantValue:pick type:MTLDataTypeUInt4 atIndex:5];
        uint8_t factor=2;
        [flags setConstantValue:&factor type:MTLDataTypeUChar withName:@"factor"];
    } else if (variant==33 || variant==82 || variant==92) {
        if ([v hasSuffix:@"_gen"]) {
            bool base=false;
            [inputs setConstantValue:&base type:MTLDataTypeBool atIndex:1];
        }
        // Typed values from the public Metal API, including inactive
        // arguments and vector fields. No shader bytes in this fixture.
        for (unsigned i:{0,3,46,53,54}) {
            uint8_t x=(i==3 || i==46);
            [inputs setConstantValue:&x type:i==0 || i==46 ? MTLDataTypeBool:MTLDataTypeUChar atIndex:i];
        }
        for (unsigned i:{0,4,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,37,38,39,40,41,42,43,46,63,64,65,66}) {
            bool x=i==12 || i==46;
            [flags setConstantValue:&x type:MTLDataTypeBool atIndex:i];
        }
        for (unsigned i:{3,5,28,29,31,32,34,35,36,47,48,49,50,51,52,53,54,55,56,57,58,59,60,61,62,67,68}) {
            uint8_t x[4]={uint8_t(i==3 || i==5 || i==29 || (variant>=82 && i==32) || (variant==92 && i==59))};
            [flags setConstantValue:x type:i==59 || i==60 ? MTLDataTypeUChar4:
                i==61 || i==62 ? MTLDataTypeUChar2:MTLDataTypeUChar atIndex:i];
        }
    } else if (variant==10 || variant==11) {
        bool invert=variant==11;
        [flags setConstantValue:&invert type:MTLDataTypeBool atIndex:3];
    }
    d.vertexFunction=(variant==8 || variant==9 || variant==33 || variant==82 || variant==92) ? [lib newFunctionWithName:v constantValues:inputs error:&e]:
        [lib newFunctionWithName:v];
    if (fragments) lib=fragments;
    d.fragmentFunction=variant ? [lib newFunctionWithName:f constantValues:flags error:&e]:
        [lib newFunctionWithName:f];
    if (e) NSLog(@"%@",e);
    assert(d.vertexFunction && d.fragmentFunction);
    d.vertexDescriptor=layout;
    d.colorAttachments[0].pixelFormat=fmt;
    if (layoutCase==127 || layoutCase==128) {
        d.colorAttachments[0].pixelFormat=MTLPixelFormatR8Unorm;
        d.colorAttachments[1].pixelFormat=MTLPixelFormatRG8Unorm;
    }
    if (layoutCase==14 || layoutCase==20 || layoutCase==21 || layoutCase==102 || (layoutCase>=108 && layoutCase<=112))
        d.colorAttachments[1].pixelFormat=MTLPixelFormatBGRA8Unorm;
    if (layoutCase==15 || layoutCase==17 || layoutCase==21 || layoutCase==113 || layoutCase==114 || layoutCase==117)
        d.depthAttachmentPixelFormat=MTLPixelFormatDepth32Float;
    if (layoutCase==16 || layoutCase==21)
        d.colorAttachments[0].writeMask=MTLColorWriteMaskRed|MTLColorWriteMaskAlpha;
    if (layoutCase==111) d.colorAttachments[2].pixelFormat=MTLPixelFormatBGRA8Unorm;
    if (layoutCase==115 || layoutCase==116) d.stencilAttachmentPixelFormat=MTLPixelFormatStencil8;
    if (layoutCase==108) d.colorAttachments[1].writeMask=MTLColorWriteMaskNone;
    if (layoutCase==40) d.colorAttachments[0].writeMask=MTLColorWriteMaskNone;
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
static id<MTLTexture> sharedTexture(id<MTLDevice> d,unsigned w,unsigned h,bool half=false) {
    NSDictionary *attrs=@{(__bridge NSString *)kIOSurfaceWidth:@(w),
        (__bridge NSString *)kIOSurfaceHeight:@(h), (__bridge NSString *)kIOSurfaceBytesPerElement:half ? @8:@4,
        (__bridge NSString *)kIOSurfaceBytesPerRow:@((w*(half ? 8:4)+63)&~63u),
        (__bridge NSString *)kIOSurfacePixelFormat:half ? @(0x52476841):@(0x42475241)};
    auto io=IOSurfaceCreate((__bridge CFDictionaryRef)attrs);
    assert(io);
    auto *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:half ? MTLPixelFormatRGBA16Float:MTLPixelFormatBGRA8Unorm width:w height:h mipmapped:NO];
    td.usage=MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead;
    td.storageMode=MTLStorageModeShared;
    auto t=[d newTextureWithDescriptor:td iosurface:io plane:0];
    CFRelease(io);assert(t);return t;
}
// Selectors 36 and 37, with the kernel's own checks and rows. YIELD stops a
// request after that many jobs, as a waiting display would. CALLS counts jobs.
static int requests=0,yieldAfter=0;
static size_t sentBytes=0;
static bool hostDraw(id<MTLTexture> dst,const unsigned *job,const void *page,const void *texels,size_t size,bool half) {
    const bool code=job[0]&8;programs+=code;
    static id<MTLCommandQueue> queue;
    if (!queue) queue=[agx newCommandQueue];
    static id<MTLRenderPipelineState> states[8];
    static id<MTLLibrary> libs[2];
    if (!libs[code]) libs[code]=[agx newLibraryWithSource:code ? program:layer options:nil error:nil];
    assert(libs[code]);
    auto &ps=states[code*4+half*2+(job[0]&1)];
    if (!ps) ps=pipeline(agx,libs[code],@"vs",@"fs",nil,job[0]&1,0,0,dst.pixelFormat);
    auto *pass=[MTLRenderPassDescriptor new];
    pass.colorAttachments[0].texture=dst;
    pass.colorAttachments[0].loadAction=MTLLoadActionLoad;
    pass.colorAttachments[0].storeAction=MTLStoreActionStore;
    auto params=[agx newBufferWithBytes:page length:4096 options:MTLResourceStorageModeShared];
    auto pix=[agx newBufferWithBytes:texels length:size options:MTLResourceStorageModeShared];
    auto cb=[queue commandBuffer];
    auto enc=[cb renderCommandEncoderWithDescriptor:pass];
    [enc setRenderPipelineState:ps];
    [enc setVertexBuffer:params offset:0 atIndex:0];[enc setFragmentBuffer:params offset:0 atIndex:0];
    [enc setFragmentBuffer:pix offset:0 atIndex:1];
    [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6];[enc endEncoding];
    [cb commit];[cb waitUntilCompleted];
    return cb.status==MTLCommandBufferStatusCompleted;
}
extern "C" int hostRender(const uint64_t *args,const void *bytes,size_t len,uint64_t *finished,void *out,size_t n) {
    using Wire=m7::LayerBatch;
    Wire batch;
    assert(batch.set(args) && n==batch.output() && len>=Wire::head+4);
    ++requests;*finished=0;
    const auto *table=(const unsigned *)bytes;
    const unsigned left=batch.left(),half=batch.half;
    const auto window=MTLRegionMake2D(batch.x,0,batch.width,batch.rows);
    auto dst=make(agx,2880,half ? 960:1920,half ? MTLPixelFormatRGBA16Float:MTLPixelFormatBGRA8Unorm);
    [dst replaceRegion:window mipmapLevel:0 withBytes:(char *)out+left bytesPerRow:batch.pitch];
    destinationBytes+=batch.rows*size_t(batch.bytes());
    unsigned kept[2]={~0u,0};
    for (unsigned i=0;i<batch.jobs;i++) {
        ++calls;if (failAt==calls) return 1;
        m7::Shape shape;
        const auto *job=table+4*i;
        alignas(4) unsigned page[1024];
        memcpy(page,(const char *)bytes+4096*(i+1),4096);
        assert(batch.shape(job,len-Wire::head,shape));
        assert(m7::layerData(page,shape) && batch.inside(page));
        const size_t texels=shape.layerSourceBytes();
        if (kept[0]!=job[3] || kept[1]<texels) {sentBytes+=texels;kept[0]=job[3];kept[1]=unsigned(texels);}
        const bool ok=hostDraw(dst,job,page,(const char *)bytes+Wire::head+size_t(job[3])*4,texels,half);
        assert(ok);
        ++*finished;
        if (yieldAfter && int(*finished)>=yieldAfter) break;
    }
    [dst getBytes:(char *)out+left bytesPerRow:batch.pitch fromRegion:window mipmapLevel:0];
    return 0;
}
// PLACEFAULT: 1 the kernel does not know the selector, 2 it cannot wire a page
// this time, 3 the GPU fails while drawing, 4 another process writes meanwhile.
static int placeFault=0,placedRequests=0,placedImages=0,placedStores=0;
static size_t placedBytes=0;
static IOSurfaceRef meddled=nullptr;
extern "C" int hostPlace(const uint64_t *args,const void *bytes,size_t len,uint64_t *finished) {
    using Wire=m7::LayerBatch;
    using Plan=m7::LayerPlan;
    *finished=0;
    if (placeFault==1) return kIOReturnUnsupported;
    Wire batch;
    assert(batch.set(args) && len>=Wire::head+4);
    const auto *table=(const unsigned *)bytes;
    Plan plan;
    memcpy(&plan,table+Plan::word,sizeof(plan));
    assert(plan.valid(batch));
    if (placeFault==2) return kIOReturnNoMemory;
    ++placedRequests;++requests;
    // The private result starts with pixels nobody may ever see.
    std::vector<unsigned> result(2880*1920,0xffdeadbe);
    const auto at=[](const Plan::Place &p,unsigned x,unsigned y) {return (char *)p.address+size_t(y)*p.pitch+4*x;};
    for (unsigned i=0;i<plan.loads;i++) {
        auto &l=plan.load[i];
        for (unsigned y=0;y<l.h;y++) {
            auto *to=result.data()+size_t(l.y-plan.top+y)*2880+l.x;
            if (l.memory) memcpy(to,at(l.from,l.x,l.y+y),4*l.w);
            else std::fill_n(to,l.w,l.color);
        }
        placedBytes+=l.memory ? size_t(l.w)*l.h*4:0;
    }
    if (meddled && placeFault==4) {
        uint32_t seed;
        assert(!IOSurfaceLock(meddled,0,&seed) && !IOSurfaceUnlock(meddled,0,&seed));
    }
    auto dst=make(agx,2880,1920);
    const auto all=MTLRegionMake2D(0,0,2880,1920);
    [dst replaceRegion:all mipmapLevel:0 withBytes:result.data() bytesPerRow:11520];
    unsigned done=0,kept[2]={~0u,0};
    while (done<batch.jobs) {
        ++calls;if (failAt==calls || placeFault==3) return kIOReturnIOError;
        m7::Shape shape;
        const auto *job=table+4*done;
        alignas(4) unsigned page[1024];
        memcpy(page,(const char *)bytes+4096*(done+1),4096);
        assert(batch.shape(job,len-Wire::head,shape,job[3]>=Plan::imported));
        assert(m7::layerData(page,shape) && batch.inside(page));
        const size_t texels=shape.layerSourceBytes();
        const unsigned image=plan.sampled(job,shape);
        assert(image || job[3]<Plan::imported);
        const void *from=image ? (const void *)plan.image[image-1].address:(const char *)bytes+Wire::head+size_t(job[3])*4;
        if (image) {++placedImages;placedBytes+=texels;}
        else if (kept[0]!=job[3] || kept[1]<texels) {sentBytes+=texels;kept[0]=job[3];kept[1]=unsigned(texels);}
        const bool ok=hostDraw(dst,job,page,from,texels,false);
        assert(ok);
        ++done;
        if (yieldAfter && int(done)>=yieldAfter) break;
    }
    [dst getBytes:result.data() bytesPerRow:11520 fromRegion:all mipmapLevel:0];
    const bool visible=plan.store && done==batch.jobs;
    placedStores+=visible;
    for (unsigned y=0;y<batch.rows;y++)
        memcpy(at(visible ? plan.target:plan.stage,batch.x,plan.top+y),result.data()+size_t(y)*2880+batch.x,4*batch.width);
    placedBytes+=size_t(batch.rows)*batch.width*4;
    *finished=done;
    return 0;
}
static std::vector<unsigned> run(id<MTLDevice> d,int mode,bool twice,bool shared) {
    // Exercise real extra colour and depth slots on the same SkyLight
    // shader pair, including a partial-mask store into an IOSurface.
    const int layoutCase=mode;
    if (layoutCase>=108) {mode=0;shared=false;}
    bool privateTarget=(mode>=67 && mode<=72 && mode!=68) || mode==82 || mode==83;
    if (privateTarget || mode==68) {shared=false;mode=mode==70 ? 18:3;}
    // A nonlinear prefix is replayed before an ordered partial LOAD or
    // sample. Compare distinct mips, slices and overlapping views in pairs.
    // The r30 drag trace loses both the destination LOAD and the sampled
    // image behind one replayed pass. Keep the two proofs independent.
    // Real indexed SkyLight draws. Some must preserve a background
    // produced by an earlier, incompatible pass in this very command.
    bool sameEncoder=layoutCase>=185 && layoutCase<=187;
    bool chain=(layoutCase>=178 && layoutCase<=180) || layoutCase==183 || sameEncoder;
    bool sameTarget=(layoutCase>=161 && layoutCase<=165) || chain || layoutCase==181 || layoutCase==184 || layoutCase==188;
    bool deferredStore=layoutCase==166 || layoutCase==168 || layoutCase==183 || layoutCase==189;
    bool reducedArea=layoutCase==167 || layoutCase==168 || layoutCase==182 || layoutCase==188;
    bool nativePair=(layoutCase>=156 && layoutCase<=168) || (layoutCase>=178 && layoutCase<=189);
    bool paired=(layoutCase>=145 && layoutCase<=155) || nativePair;
    bool delayed=(layoutCase>=135 && layoutCase<=144) || paired;
    bool arrayPrefix=layoutCase>=137 && layoutCase<=142;
    bool mipPrefix=layoutCase==139 || layoutCase==140;
    bool samplePrefix=layoutCase==126 || layoutCase==136 || layoutCase==143 || layoutCase==144 || paired;
    const bool sub=(mode>=84 && mode<=87) || mode==102 || arrayPrefix;
    const NSUInteger mip=sub && mode!=85 && (!arrayPrefix || mipPrefix),
                     slice=sub && mode!=84 && !mipPrefix;
    if (sub) {privateTarget=true;shared=false;mode=mode==87 ? 18:0;}
    if (mode==88 || mode==89) {privateTarget=true;shared=false;mode=3;}
    if (mode==65 || mode==66 || mode==53 || mode==54 || mode==14 || mode==20 || mode==21 || (mode>=29 && mode<=46)) mode=3;
    if ((layoutCase>=123 && layoutCase<=126) || delayed) {
        mode=samplePrefix ? 99:104;privateTarget=layoutCase!=135;
    }
    if (paired) {privateTarget=false;shared=layoutCase!=145 && layoutCase!=147;}
    if (nativePair) mode=layoutCase==158 ? 8:3;
    bool shadow=layoutCase>=169 && layoutCase<=172;
    if (shadow) mode=3;
    bool planes=layoutCase==127 || layoutCase==128;
    // air2ir3 55865cc sl_alpha_texture. Use procedural samples, varying
    // alpha and a synthetic background. Cross every edge in pixel space.
    bool alpha=layoutCase>=131 && layoutCase<=134;
    if (alpha) mode=3;
    bool sdr=layoutCase==129 || layoutCase==130;
    if (planes || sdr) mode=planes ? 2:3;
    bool sys=mode>=2 && mode<10,texture=sys && mode>=3,uber=mode==8 || mode==9;
    const unsigned w=privateTarget ? 128:96,h=privateTarget ? 120:64;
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
          "struct TwoColors {float4 main [[color(0)]]; float4 aux [[color(1)]];};\n"
          "struct Triple {float4 a [[color(0)]]; float4 b [[color(1)]]; float4 c [[color(2)]];};\n"
          "fragment Triple triple(constant float4 &c [[buffer(2)]]) {return {c,float4(1,0,0,1),float4(0,0,1,1)};}\n"
          "fragment TwoColors bothColors(constant float4 &c [[buffer(2)]]) {return {c,float4(1,0,0,1)};}\n"
          "fragment float4 shaded(constant float4 &c [[buffer(2)]]) {return c*float4(0.5,1,0.25,1)+float4(0,0.125,0,0);}\n"
          "constant bool shiftTone [[function_constant(3)]];\n"
          "fragment float4 specialized(constant float4 &c [[buffer(2)]]) {return shiftTone ? c*0.5f:c;}\n"
          "constant float2 points[4]={{-.75,-.75},{.75,-.75},{-.75,.75},{.75,.75}};\n"
          "vertex float4 byIndex(uint idx [[vertex_id]]) {return float4(points[idx],0,1);}\n"
          "constant uint4 pick [[function_constant(5)]];\n"
          "constant uchar factor [[function_constant(6)]];\n"
          "fragment float4 typed(constant float4 &c [[buffer(2)]]) {return pick.z==7 && factor==2 ? c*.5f:c;}\n"
          "fragment float4 uniformOpacity(constant float4 &c [[buffer(2)]], constant float &k [[buffer(5)]]) {return k>.5f ? c*.5f:c+.125f;}\n"
          "fragment float4 variableOpacity(constant float4 &c [[buffer(2)]],float4 p [[position]]) {return p.x>.5f ? c*.5f:c+.125f;}\n"
          "fragment float4 toneScale(constant float4 &c [[buffer(2)]]) {return abs(c-.5f);}\n"
          "fragment float4 uniformColor(constant float4 &c [[buffer(2)]], constant uint &flag [[buffer(5)]]) {return flag==3 ? c*0.5f : c+0.125f;}\n"
          "fragment float4 clipped(constant float4 &c [[buffer(2)]]) {return saturate(c*2.0f);}\n"
          "vertex float4 choosePosition(uint i [[vertex_id]], device const float2 *v [[buffer(3)]], constant uint &k [[buffer(5)]]) {return k==3 ? float4(v[i],0,1):float4(v[i],0,2);}\n"
          "fragment float4 varyingColor(float4 p [[position]]) {return p.x<40 ? float4(1):float4(0);}\n"
          "vertex float4 cornerByID(ushort i [[vertex_id]]) {float x=(i==0 || i==3) ? -.75f:.75f;return float4(x,i>1 ?.75f:-.75f,0,1);}\n"
          "fragment float4 modes(constant float4 &c [[buffer(2)]],constant uint &k [[buffer(5)]]) {float4 a=(k&1) ? c*.5f:c+.125f;return (k&4) ? 1.f-a:a-.125f;}\n"
          "fragment float4 reverseColor(constant float4 &c [[buffer(2)]]) {return saturate(float4(.875f)-c);}\n"
          "fragment float4 affine(constant float4 &c [[buffer(2)]]) {return fma(c,float4(.5f),float4(.125f));}\n"
          "fragment float4 drifting(constant float4 &c [[buffer(2)]],float4 p [[position]]) {return (p.x<42.f ? c*0.5f:c)+.125f;}\n"
          "fragment float4 bounded(constant float4 &c [[buffer(2)]]) {return clamp(c*2.f-.25f,0.f,1.f);}\n"
          "fragment float4 ceilingOne(constant float4 &c [[buffer(2)]]) {return min(1.f,c*2.f);}\n"
          "fragment float4 mixRange(constant float4 &c [[buffer(2)]]) {return mix(float4(.125f),float4(.875f),c);}\n"
          "fragment float4 satRange(constant float4 &c [[buffer(2)]]) {return saturate(c*2.f)*.75f;}\n"
          "fragment float4 signedInput(constant int4 &c [[buffer(2)]]) {return float4(c)*.125f+.25f;}\n"
          "fragment float4 unsignedInput(constant uint4 &c [[buffer(2)]]) {return float4(c)*.0625f;}\n"
          "fragment float4 ceilingThird(constant float4 &c [[buffer(2)]]) {return min(.333f,c);}\n"
          "fragment float4 ceilingHalf(constant float4 &c [[buffer(2)]]) {return min(.5f,c);}\n"
          "fragment float4 branchColor(constant float4 &c [[buffer(2)]],constant uint &k [[buffer(5)]]) {"
          "switch (k&7u) {case 0:return sin(c);case 1:return c*.125f;case 2:return c+.125f;"
          "case 3:return saturate(c*2.f);case 4:return c-.125f;case 5:return c*.875f-.125f;"
          "case 6:return c*.5f;default:return c;}}\n"
          "vertex float4 switchCorners(uint i [[vertex_id]],device const float2 *v [[buffer(3)]]) {"
          "switch(i) {case 0:return float4(v[0],0,1);case 1:return float4(.75f,v[1].y,0,1);"
          "case 2:return float4(v[2].x,.75f,0,1);case 3:return float4(v[3],0,1);default:return float4(0,0,0,1);}}\n"
          "fragment float4 mixedTone(constant float4 &c [[buffer(2)]]) {return mix(float4(0),c,float4(.625f));}\n"
          "fragment float4 projected(constant float4 &c [[buffer(2)]]) {return float4(dot(c.xy,float2(1,0)),c.yzw);}\n"
          "fragment float4 readPixel(float4 p [[position]],texture2d<float,access::read> t [[texture(0)]]) {return t.read(uint2(p.xy));}\n"
          "fragment half4 readHalf(float4 p [[position]],texture2d<half,access::read> t [[texture(0)]]) {return t.read(uint2(p.xy));}\n"
          "fragment float4 shiftedPixel(float4 p [[position]],texture2d<float,access::read> t [[texture(0)]]) {return t.read(uint2(p.xy)+uint2(1,0));}\n"
          "struct UVPair {float4 pos [[position]];float2 uv;};\n"
          "vertex UVPair texturedPosition(uint i [[vertex_id]],device const float2 *v [[buffer(3)]],device const float2 *uv [[buffer(4)]]) {return {float4(v[i],0,1),uv[i]};}\n"
          "fragment half4 sampleHalf(UVPair in [[stage_in]],texture2d<half> tex [[texture(0)]],sampler s [[sampler(0)]]) {return tex.sample(s,in.uv);}\n"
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
    auto state=pipeline(d,lib,uber ? @"UberCompositeVertex":sys ? (texture ? @"SimpleVertex":@"SimpleColorVertex"):mode>=106 ? @"texturedPosition":mode==95 || mode==96 ? @"switchCorners":mode==61 || mode==62 ? @"choosePosition":mode==50 ? @"byIndex":mode>=73 && mode<=74 ? @"cornerByID":@"positionForApp",
         shadow ? @"ShadowCompositeFragment":layoutCase>=173 && layoutCase<=175 ? @"uniformOpacity":
         layoutCase==176 ? @"variableOpacity":layoutCase==177 ? @"toneScale":
         planes ? @"ColorFillYCbCr":alpha ? @"AlphaTextureFragment":sdr ? @"SimpleTextureScaleToSDRFragment":
         uber ? @"UberCompositeFragment":sys ? (texture ? (mode==4 ? @"SimpleTextureTintFragment":@"SimpleTextureFragment"):@"SimpleColorFragment"):
              (mode==58 || mode==59 || mode==61 || mode==62 ? @"uniformColor":
               layoutCase==118 ? @"mixRange":layoutCase==119 ? @"satRange":layoutCase==120 ? @"signedInput":
               layoutCase==121 ? @"unsignedInput":layoutCase==122 ? @"ceilingThird":
               layoutCase==111 ? @"triple":layoutCase>=108 && layoutCase<=110 ? @"bothColors":mode==97 ? @"mixedTone":mode==98 ? @"projected":mode==99 ? @"readPixel":
               mode==100 ? @"readHalf":mode==101 ? @"shiftedPixel":mode>=106 ? @"sampleHalf":
               mode==90 ? @"bounded":mode==91 ? @"ceilingOne":mode==92 ? @"ceilingHalf":
               mode==93 || mode==94 ? @"branchColor":mode==75 ? @"reverseColor":mode==76 ? @"affine":mode>=77 && mode<=80 ? @"modes":
               mode==81 ? @"drifting":mode==60 ? @"clipped":mode==63 ? @"varyingColor":mode==51 ? @"typed":mode==1 ? @"nonlinear":mode==10 || mode==11 ? @"specialized":@"shaded"),
         desc,(mode==2 && !planes) || (alpha && layoutCase!=131) || layoutCase==163 || shadow,
         shadow ? (layoutCase==170 || layoutCase==172 ? 170:169):(mode>=8 && mode<=11) || mode==51 ? mode:0,layoutCase);
    auto dst=planes ? make(d,w,h,MTLPixelFormatR8Unorm):shared ? sharedTexture(d,w,h):make(d,w,h);
    auto makePrivate=[&](unsigned dx,unsigned dy) {
        auto *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                    width:dx height:dy mipmapped:NO];
        td.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget;
        if (layoutCase==125) td.usage|=MTLTextureUsageShaderWrite;
        td.storageMode=MTLStorageModePrivate;
        return [d newTextureWithDescriptor:td];
    };
    if (sub) {
        auto td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
               width:w<<mip height:h<<mip mipmapped:!!mip];
        td.storageMode=MTLStorageModePrivate;
        td.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget;
        if (slice) {td.textureType=MTLTextureType2DArray;td.arrayLength=2;}
        dst=[d newTextureWithDescriptor:td];assert(dst);
    } else if (privateTarget) dst=makePrivate(w,h);
    auto *p=[MTLRenderPassDescriptor new];
    p.colorAttachments[0].texture=dst;
    if (planes) {
        auto *a=p.colorAttachments[1];
        a.texture=make(d,w,h,MTLPixelFormatRG8Unorm);
        a.loadAction=MTLLoadActionClear;a.storeAction=MTLStoreActionStore;
        a.clearColor=MTLClearColorMake(.25,.5,0,1);
    }
    p.colorAttachments[0].level=mip;
    p.colorAttachments[0].slice=slice;
    p.colorAttachments[0].loadAction=MTLLoadActionClear;
    p.colorAttachments[0].clearColor=MTLClearColorMake(.125,.5,.25,1);
    p.colorAttachments[0].storeAction=MTLStoreActionStore;
    if (layoutCase==14 || layoutCase==20 || layoutCase==21 || layoutCase==102 || (layoutCase>=108 && layoutCase<=112)) {
        auto *slot=p.colorAttachments[1];
        slot.texture=layoutCase==112 ? make(d,w*2,h*2):make(d,w,h);
        if (layoutCase==111) {
            auto *third=p.colorAttachments[2];
            third.texture=make(d,w,h);
            third.loadAction=MTLLoadActionClear;
            third.clearColor=MTLClearColorMake(0,1,0,1);
            third.storeAction=MTLStoreActionStore;
        }
        if (layoutCase==102) {
            auto td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                       width:w*2 height:h*2 mipmapped:YES];
            td.usage=MTLTextureUsageRenderTarget;
            td.storageMode=MTLStorageModeShared;
            slot.texture=[d newTextureWithDescriptor:td];slot.level=1;
        }
        slot.loadAction=MTLLoadActionClear;
        slot.clearColor=MTLClearColorMake(0,1,0,1);
        slot.storeAction=layoutCase==20 || layoutCase==102 || (layoutCase>=108 && layoutCase<=111) ? MTLStoreActionStore:MTLStoreActionDontCare;
    }
    if (layoutCase==15 || layoutCase==17 || layoutCase==21 || layoutCase==113 || layoutCase==114 || layoutCase==117) {
        auto *depth=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float
                          width:w height:h mipmapped:NO];
        depth.usage=MTLTextureUsageRenderTarget;depth.storageMode=MTLStorageModePrivate;
        p.depthAttachment.texture=[d newTextureWithDescriptor:depth];
        assert(p.depthAttachment.texture);
        p.depthAttachment.loadAction=MTLLoadActionClear;
        p.depthAttachment.clearDepth=1;
        p.depthAttachment.storeAction=layoutCase==113 ? MTLStoreActionStore:MTLStoreActionDontCare;
    }
    if (layoutCase==115 || layoutCase==116) {
        auto *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatStencil8
                         width:w height:h mipmapped:NO];
        td.usage=MTLTextureUsageRenderTarget;
        td.storageMode=MTLStorageModePrivate;
        p.stencilAttachment.texture=[d newTextureWithDescriptor:td];
        p.stencilAttachment.loadAction=MTLLoadActionClear;
        p.stencilAttachment.clearStencil=5;
        p.stencilAttachment.storeAction=MTLStoreActionDontCare;
    }
    auto queue=[d newCommandQueue];
    id<MTLTexture> priorInput=nil;
    if ((layoutCase>=123 && layoutCase<=126) || delayed) {
        auto pre=[queue commandBuffer];auto copy=[pre blitCommandEncoder];
        auto buf=[d newBufferWithLength:w*h*8 options:MTLResourceStorageModeShared];
        memset(buf.contents,0x38,w*h*4);
        memset((uint8_t *)buf.contents+w*h*4,0x97,w*h*4);
        priorInput=(layoutCase==136 || layoutCase>=143) ? make(d,w,h):makePrivate(w,h);
        if (paired && layoutCase>=147) priorInput=sharedTexture(d,w,h);
        for (id<MTLTexture> t in @[dst,priorInput])
            [copy copyFromBuffer:buf sourceOffset:(paired && t==priorInput ? w*h*4:0) sourceBytesPerRow:w*4 sourceBytesPerImage:w*h*4
                sourceSize:MTLSizeMake(w,h,1) toTexture:t destinationSlice:(t==dst ? slice:0) destinationLevel:(t==dst ? mip:0)
                destinationOrigin:MTLOriginMake(0,0,0)];
        [copy endEncoding];[pre commit];[pre waitUntilCompleted];assert(pre.status==MTLCommandBufferStatusCompleted);
        usleep(20000);
    }
    if (sub) {
        // Poison the unselected base subresource. A write to slice 0
        // or level 0 must not be masked by reading back the same mistake.
        NSUInteger row=4*dst.width,n=row*dst.height;
        auto src=[d newBufferWithLength:n options:MTLResourceStorageModeShared];
        memset(src.contents,0xa7,n);
        auto pre=[queue commandBuffer];auto copy=[pre blitCommandEncoder];
        [copy copyFromBuffer:src sourceOffset:0 sourceBytesPerRow:row sourceBytesPerImage:n
            sourceSize:MTLSizeMake(dst.width,dst.height,1) toTexture:dst destinationSlice:0
            destinationLevel:0 destinationOrigin:MTLOriginMake(0,0,0)];
        [copy endEncoding];[pre commit];[pre waitUntilCompleted];assert(pre.status==MTLCommandBufferStatusCompleted);
        usleep(20000);
    }
    auto cb=[queue commandBuffer];
    id<MTLBuffer> stream=nil;
    bool mixed=mode==47 || mode==48;
    float points[]={-.75f,-.75f,.75f,-.75f,-.75f,.75f,.75f,.75f};
    void *owner=nullptr;
    if (mixed) {
        auto src=[d newBufferWithLength:16384 options:MTLResourceStorageModeShared];
        stream=[d newBufferWithLength:16384 options:MTLResourceStorageModeShared];
        memcpy((char *)src.contents+16,points,sizeof points);
        memset(stream.contents,0,16384);
        auto blit=[cb blitCommandEncoder];
        blit.label=@"vertex upload";
        assert(blit.device==d);
        [blit pushDebugGroup:@"fill"];
        [blit fillBuffer:stream range:NSMakeRange(0,16384) value:0xab];
        [blit popDebugGroup];
        [blit copyFromBuffer:src sourceOffset:0 toBuffer:stream destinationOffset:0 size:16384];
        [blit endEncoding];
        assert(*(uint32_t *)stream.contents==0);
    } else if (mode==49) {
        assert(!posix_memalign(&owner,16384,16384));
        memset(owner,0,16384);
        stream=[d newBufferWithBytesNoCopy:owner length:16384 options:MTLResourceStorageModeShared
                            deallocator:^(void *ptr,NSUInteger){free(ptr);}];
        assert(stream);
    }
    id<MTLBuffer> exposed=nil;
    if (samplePrefix || (mode>=55 && mode<=57) || (mode>=103 && mode<=105)) {
        MTLRenderPassDescriptor *other=[p copy];
        if (layoutCase>=123 && layoutCase<=126 && layoutCase!=124) other.colorAttachments[0].texture=makePrivate(w,h);
        if (layoutCase==135 || layoutCase==136) other.colorAttachments[0].texture=makePrivate(w,h);
        if (arrayPrefix) {
            auto slot=other.colorAttachments[0];
            if (layoutCase&1) {slot.slice=0;slot.level=0;}
            if (layoutCase>=141) {
                slot.texture=[dst newTextureViewWithPixelFormat:dst.pixelFormat textureType:MTLTextureType2D
                                  levels:NSMakeRange(0,1) slices:NSMakeRange(slot.slice,1)];
                assert(slot.texture);slot.slice=0;
            }
        }
        if (paired) {
            if (layoutCase==149) other.colorAttachments[0].texture=priorInput;
            else if (layoutCase==150 || sameTarget) other.colorAttachments[0].texture=dst;
            else if (layoutCase==151) {
                auto td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:priorInput.pixelFormat
                      width:w height:h mipmapped:NO];
                td.storageMode=MTLStorageModeShared;
                td.usage=MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead;
                other.colorAttachments[0].texture=[d newTextureWithDescriptor:td iosurface:priorInput.iosurface plane:0];
                assert(other.colorAttachments[0].texture);
            } else other.colorAttachments[0].texture=makePrivate(w,h);
        } else if (layoutCase>=143) {
            other.colorAttachments[0].texture=layoutCase==143 ? priorInput:
                [priorInput newTextureViewWithPixelFormat:priorInput.pixelFormat];
            assert(other.colorAttachments[0].texture);
        }
        // The prefix is unrelated. Reject its attachment before the
        // unsupported shader is bound and keep both diagnostics.
        if (layoutCase==189) other.colorAttachments[0].storeAction=MTLStoreActionDontCare;
        auto prefix=[cb renderCommandEncoderWithDescriptor:other];
        id<MTLLibrary> firstLibrary=lib;
        if (nativePair) {
            firstLibrary=[d newLibraryWithSource:@"#include <metal_stdlib>\nusing namespace metal;\n"
               "vertex float4 positionForApp(uint i [[vertex_id]],device const float2 *p [[buffer(3)]]) {return float4(p[i],0,1);}\n"
               "fragment float4 nonlinear(constant float4 &v [[buffer(2)]]) {return sin(v);}\n" options:nil error:&error];
            assert(firstLibrary);
        }
        if (layoutCase==181) {
            // Declared writable: the geometry behind it may still change.
            firstLibrary=[d newLibraryWithSource:@"#include <metal_stdlib>\nusing namespace metal;\n"
               "vertex float4 positionForApp(uint i [[vertex_id]],device float2 *p [[buffer(3)]]) {return float4(p[i],0,1);}\n"
               "fragment float4 nonlinear(constant float4 &v [[buffer(2)]]) {return sin(v);}\n" options:nil error:&error];
            assert(firstLibrary);
        }
        [prefix setRenderPipelineState:pipeline(d,firstLibrary,@"positionForApp",@"nonlinear",nil,false)];
        if (layoutCase==181) {
            float data[48]{};
            memcpy(data,points,sizeof points);
            float quad[]={8,4,0,0,88,4,1,0,8,60,0,1,88,60,1,1};
            memcpy(data+16,quad,sizeof quad);
            exposed=[d newBufferWithBytes:data length:sizeof data options:MTLResourceStorageModeShared];
            [prefix setVertexBuffer:exposed offset:0 atIndex:3];
        } else [prefix setVertexBytes:points length:sizeof points atIndex:3];
        float red[4]={1,0,0,1};
        [prefix setFragmentBytes:red length:16 atIndex:2];
        [prefix drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
        [prefix endEncoding];
        if (paired || mode==57 || mode>=103) p.colorAttachments[0].loadAction=MTLLoadActionLoad;
    }
    id<MTLTexture> uploaded=nil;
    if (layoutCase==71 || layoutCase==72 || layoutCase==88 || layoutCase==89) {
        uploaded=makePrivate(8,8);
        if (layoutCase==89) {
            auto td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:8 height:8 mipmapped:YES];
            td.storageMode=MTLStorageModePrivate;td.usage=MTLTextureUsageShaderRead;
            uploaded=[d newTextureWithDescriptor:td];assert(uploaded);
        }
        auto buf=[d newBufferWithLength:2304 options:MTLResourceStorageModeShared];
        for (unsigned y=0;y<8;y++) for (unsigned x=0;x<8;x++)
            ((uint32_t *)buf.contents)[64+64*y+x]=0xff002040u+(8*y+x)*0x030201;
        auto copy=[cb blitCommandEncoder];
        [copy copyFromBuffer:buf sourceOffset:256 sourceBytesPerRow:256 sourceBytesPerImage:2048
              sourceSize:MTLSizeMake(8,8,1) toTexture:uploaded destinationSlice:0 destinationLevel:0
              destinationOrigin:MTLOriginMake(0,0,0)];
        if (layoutCase==72) {
            // A later write to the original source invalidates forwarding.
            [copy fillBuffer:buf range:NSMakeRange(0,2304) value:0];
        }
        [copy endEncoding];
        if (layoutCase==88) {
            auto scratch=makePrivate(8,8);
            auto second=[cb blitCommandEncoder];
            [second copyFromBuffer:buf sourceOffset:0 sourceBytesPerRow:256 sourceBytesPerImage:2048
                  sourceSize:MTLSizeMake(8,8,1) toTexture:scratch destinationSlice:0 destinationLevel:0
                  destinationOrigin:MTLOriginMake(0,0,0)];
            [second endEncoding];
        }
    }
    if (deferredStore) p.colorAttachments[0].storeAction=MTLStoreActionUnknown;
    if (reducedArea) {p.renderTargetWidth=80;p.renderTargetHeight=48;}
    auto enc=[cb renderCommandEncoderWithDescriptor:p];assert(enc);
    if (deferredStore) [enc setColorStoreAction:MTLStoreActionStore atIndex:0];
    if (reducedArea && layoutCase!=182) {
        [enc setViewport:MTLViewport{0,0,80,48,0,1}];
        [enc setScissorRect:MTLScissorRect{0,0,80,48}];
    }
    if (layoutCase==159 || layoutCase==162) [enc setScissorRect:MTLScissorRect{7,17,82,23}];
    if (mixed) {
        enc.label=@"mixed";
        assert(enc.device==d);
        [enc insertDebugSignpost:@"before draw"];
        [enc setBlendColorRed:1 green:0 blue:0 alpha:1];
    }
    if (shared) {
        [enc setCullMode:MTLCullModeNone];
        [enc setTriangleFillMode:MTLTriangleFillModeFill];
        [enc setFrontFacingWinding:MTLWindingCounterClockwise];
        [enc setDepthStencilState:nil];
    }
    if (p.stencilAttachment.texture) {
        auto *ds=[MTLDepthStencilDescriptor new];
        auto *face=[MTLStencilDescriptor new];
        face.readMask=15;
        face.stencilCompareFunction=MTLCompareFunctionEqual;
        ds.frontFaceStencil=face;
        ds.backFaceStencil=face;
        [enc setDepthStencilState:[d newDepthStencilStateWithDescriptor:ds]];
        [enc setStencilReferenceValue:layoutCase==115 ? 21:6];
    }
    if (p.depthAttachment.texture) {
        auto *ds=[MTLDepthStencilDescriptor new];
        ds.depthCompareFunction=layoutCase==17 ? MTLCompareFunctionNever:MTLCompareFunctionAlways;
        if (layoutCase==113) ds.depthCompareFunction=MTLCompareFunctionLess;
        if (layoutCase==114) ds.depthCompareFunction=MTLCompareFunctionGreater;
        if (layoutCase==117) ds.depthWriteEnabled=YES;
        auto s=[d newDepthStencilStateWithDescriptor:ds];assert(s);
        [enc setDepthStencilState:s];
    }
    [enc setRenderPipelineState:state];
    float f[]={.25f,.25f,.75f,.5f,1,0,0,0};
    if (layoutCase==120 || layoutCase==121) {
        int32_t values[]={layoutCase==120 ? -1:1,3,6,8};memcpy(f,values,16);
    }
    if (layoutCase>=173 && layoutCase<=175) {
        float k=layoutCase==173 ? .25f:layoutCase==174 ? .75f:.5f;
        [enc setFragmentBytes:&k length:4 atIndex:5];
    }
    if (mode==93 || mode==94) {
        uint32_t flag=0xb7000000u | (mode==93 ? 5:0);
        [enc setFragmentBytes:&flag length:4 atIndex:5];
    }
    if (mode>=77 && mode<=80) {
        uint32_t flag=0xa5000000u | (mode-77)%2 | ((mode-77)/2)*4;
        [enc setFragmentBytes:&flag length:4 atIndex:5];
    }
    if (mode>=58 && mode<=62) {
        uint32_t flag=mode==58 || mode==61 ? 3:1;
        [enc setFragmentBytes:&flag length:4 atIndex:5];
        flag=4-flag;
        [enc setVertexBytes:&flag length:4 atIndex:5];
    }
    if (sys) {
        float mat[16]={2.f/w,0,0,0,0,-2.f/h,0,0,0,0,1,0,-1,1,0,1};
        [enc setVertexBytes:mat length:sizeof mat atIndex:1];
        if (texture) {
            float k=mode==4 || sdr ? 8:1;
            float v[]={8,4,0,0,88,4,k,0,8,60,0,k,88,60,k,k};
            if (alpha || shadow) {
                float dx=shadow ? (layoutCase<171 ? 0.f:-.35f):(layoutCase-132)*.25f;
                for(unsigned i=0;i<4;i++) {
                    v[4*i+2]=(i&1 ? 9.375f:-1.375f)+dx;
                    v[4*i+3]=(i&2 ? 9.25f:-1.25f);
                }
            }
            if (layoutCase==188) for (unsigned i=0;i<4;i++) {
                v[4*i]=(i&1) ? 84.f:12.f;
                v[4*i+1]=(i&2) ? 56.f:8.f;
            }
            if (layoutCase==164) v[0]+=3; // genuine trapezoid, no rectangular overwrite
            if (exposed) [enc setVertexBuffer:exposed offset:64 atIndex:0];
            else if (layoutCase==160 || layoutCase==165) {
                id<MTLBuffer> vbuf=[d newBufferWithBytes:v length:sizeof v options:MTLResourceStorageModeShared];
                [enc setVertexBuffer:vbuf offset:0 atIndex:0];
            } else [enc setVertexBytes:v length:sizeof v atIndex:0];
            auto fmt=layoutCase==29 ? MTLPixelFormatR8Unorm:layoutCase==30 ? MTLPixelFormatRG8Unorm:
                layoutCase==41 ? MTLPixelFormatR16Float:layoutCase==42 ? MTLPixelFormatRG16Float:
                layoutCase==43 ? MTLPixelFormatRGBA8Unorm_sRGB:layoutCase==44 ? MTLPixelFormatBGRA8Unorm_sRGB:
                layoutCase==45 ? MTLPixelFormatRGB10A2Unorm:layoutCase==46 ? MTLPixelFormatBGR10A2Unorm:
                layoutCase==31 || layoutCase==130 ? MTLPixelFormatRGBA16Float:MTLPixelFormatBGRA8Unorm;
            auto src=(layoutCase==54 || nativePair) ? sharedTexture(d,8,8):make(d,8,8,fmt);
            unsigned a[64];for(unsigned i=0;i<64;i++)a[i]=0xff002040u+i*0x030201;
            if (layoutCase==163)
                for (unsigned i=0;i<64;i++) a[i]=0x80381020u; // valid premultiplied input
            if (shadow) for (unsigned i=0;i<64;i++) a[i]=0xc0000000u|((i*3u)<<16)|(i<<8)|(63-i);
            if (alpha) for (unsigned i=0;i<64;i++) a[i]=(a[i]&0xffffffu)|
                (((i*13u+layoutCase*21u)&255u)<<24);
            _Float16 values[64][4];
            for (unsigned i=0;i<64;i++) {
                values[i][0]=i/32.f-.25f;values[i][1]=.625f;values[i][2]=.25f;values[i][3]=1;
            }
            if (layoutCase==41 || layoutCase==42) {
                unsigned lanes=layoutCase-40;
                for (unsigned i=0;i<64;i++) memcpy((char*)a+2*i*lanes,values[i],lanes*2);
            }
            unsigned row=layoutCase==41 ? 16:layoutCase==31 || layoutCase==130 ? 64:layoutCase==30 ? 16:layoutCase==29 ? 8:32;
            const void *image=layoutCase==31 || layoutCase==130 ? (const void*)values:(const void*)a;
            if (uploaded) src=uploaded;
            else if (layoutCase==53 || layoutCase==67 || layoutCase==69) {
                auto *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:fmt width:8 height:8 mipmapped:NO];
                td.usage=MTLTextureUsageShaderRead;td.storageMode=MTLStorageModePrivate;
                src=[d newTextureWithDescriptor:td];assert(src);
                auto buf=[d newBufferWithLength:2048 options:MTLResourceStorageModeShared];
                for (unsigned y=0;y<8;y++) memcpy((char *)buf.contents+256*y,a+8*y,32);
                auto upload=[queue commandBuffer];
                auto copy=[upload blitCommandEncoder];
                [copy copyFromBuffer:buf sourceOffset:0 sourceBytesPerRow:256 sourceBytesPerImage:2048
                      sourceSize:MTLSizeMake(8,8,1) toTexture:src destinationSlice:0 destinationLevel:0
                      destinationOrigin:MTLOriginMake(0,0,0)];
                [copy endEncoding];[upload commit];[upload waitUntilCompleted];
                assert(upload.status==MTLCommandBufferStatusCompleted);
                usleep(30000);
            } else [src replaceRegion:MTLRegionMake2D(0,0,8,8) mipmapLevel:0 withBytes:image bytesPerRow:row];
            if (shared) {
                id<MTLTexture> textures[]={src};
                [enc setFragmentTextures:textures withRange:NSMakeRange(0,1)];
            } else [enc setFragmentTexture:src atIndex:0];
            if (uber || shadow) [enc setFragmentBytes:f length:sizeof f atIndex:0];
            if (mode==4) [enc setFragmentBytes:f length:sizeof f atIndex:0];
            else {
                auto *s=[MTLSamplerDescriptor new];s.minFilter=s.magFilter=MTLSamplerMinMagFilterLinear;
                id<MTLSamplerState> samplers[]={[d newSamplerStateWithDescriptor:s]};
                if (shared) [enc setFragmentSamplerStates:samplers withRange:NSMakeRange(0,1)];
                else [enc setFragmentSamplerState:samplers[0] atIndex:0];
            }
        } else {
            float v[]={.5,0,0,.5,8,4,0,.5,0,.5,88,4,0,0,.5,.5,8,60,.5,.5,.5,.5,88,60};
            if (planes) {
                float coeffs[]={.25,.5,.25,.125, -.125,-.375,.5,.5, .5,-.375,-.125,.5};
                if (layoutCase==128) coeffs[0]=2;
                [enc setFragmentBytes:coeffs length:sizeof coeffs atIndex:5];
            }
            [enc setVertexBytes:v length:sizeof v atIndex:0];
        }
    } else {
        if (stream) {
            id<MTLBuffer> buffers[]={stream};
            NSUInteger offsets[]={0};
            [enc setVertexBuffers:buffers offsets:offsets withRange:NSMakeRange(3,1)];
            [enc setVertexBufferOffset:16 atIndex:3];
        } else if (mode>=99) {
            for (auto &x:points) x=x>0 ? 1:-1;
            if (mode==104) points[0]=-.5f;
            if (paired || mode==105) [enc setScissorRect:MTLScissorRect{0,0,w-1,h}];
            [enc setVertexBytes:points length:sizeof points atIndex:3];
            if (mode<=101 || mode>=106) {
                unsigned dx=w+(mode==101);
                auto src=make(d,dx,h);
                std::vector<unsigned> pattern(dx*h);
                for (unsigned j=0;j<h;j++) for (unsigned i=0;i<dx;i++)
                    pattern[j*dx+i]=0xff000000 | ((i*137+j*863)*251&0xffffff);
                [src replaceRegion:MTLRegionMake2D(0,0,dx,h) mipmapLevel:0
                         withBytes:pattern.data() bytesPerRow:dx*4];
                [enc setFragmentTexture:priorInput ?: src atIndex:0];
                if (mode>=106) {
                    float uv[]={0,1,1,1,0,0,1,0};
                    [enc setVertexBytes:uv length:sizeof uv atIndex:4];
                    auto sd=[MTLSamplerDescriptor new];
                    if (mode==107) sd.minFilter=sd.magFilter=MTLSamplerMinMagFilterLinear;
                    [enc setFragmentSamplerState:[d newSamplerStateWithDescriptor:sd] atIndex:0];
                }
            }
        } else if (mode==55 || mode==57) {
            [enc setVertexBytes:points length:sizeof points atIndex:3];
        } else if (mode!=50) {
            auto vb=[d newBufferWithBytes:points length:sizeof points options:MTLResourceStorageModeShared];
            [enc setVertexBuffer:vb offset:0 atIndex:3];
        }
        [enc setFragmentBytes:f length:16 atIndex:2];
    }
    uint16_t ix[]={0,1,2,2,1,3,0,1,2,2,1,3};
    if (mode==73 || mode==74) {ix[4]=3;ix[5]=mode==74 ? 8:0;}
    if (mode==96) ix[5]=8;
    auto ib=[d newBufferWithBytes:ix length:sizeof ix options:MTLResourceStorageModeShared];
    for (int i=0;i<(twice ? 2:1);i++) {
        if (i) {f[0]=.875;[enc setFragmentBytes:f length:16 atIndex:2];}
        if (nativePair && layoutCase!=156) {
            [enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:6 indexType:MTLIndexTypeUInt16
                           indexBuffer:ib indexBufferOffset:0];
        } else if (samplePrefix || (mode>=55 && mode<=57) || (mode>=103 && mode<=105)) {
            [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
        } else if (layoutCase==32) {
            uint16_t strip[]={0,1,2,3,3};
            auto vb=[d newBufferWithBytes:strip length:sizeof strip options:MTLResourceStorageModeShared];
            [enc drawIndexedPrimitives:MTLPrimitiveTypeTriangleStrip indexCount:5 indexType:MTLIndexTypeUInt16 indexBuffer:vb indexBufferOffset:0];
        } else [enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:(mode==12 ? 12:6) indexType:MTLIndexTypeUInt16 indexBuffer:ib indexBufferOffset:0];
    }
    if (!sameEncoder) [enc endEncoding];
    if (chain) {
        // Alpha over a subrectangle. A fault replays only the unpublished
        // encoder, including the first draw if both still share one.
        auto layer=sameEncoder ? enc:[cb renderCommandEncoderWithDescriptor:p];
        bool mask=layoutCase==183 || layoutCase==185;
        if (deferredStore) [layer setColorStoreAction:MTLStoreActionStore atIndex:0];
        auto ps=pipeline(d,lib,@"SimpleVertex",mask ? @"ShadowCompositeFragment":@"SimpleTextureFragment",
                         desc,true,mask ? 169:0);
        [layer setRenderPipelineState:ps];
        float mat[16]={2.f/w,0,0,0,0,-2.f/h,0,0,0,0,1,0,-1,1,0,1};
        float quad[]={0,0,0,0,96,0,1,0,0,64,0,1,96,64,1,1};
        if (mask) {
            for (unsigned i=0;i<4;i++) {
                quad[4*i+2]=(i&1) ? 10.f:-2.f;
                quad[4*i+3]=(i&2) ? 10.f:-2.f;
            }
            [layer setFragmentBytes:f length:sizeof f atIndex:0];
        }
        [layer setVertexBytes:mat length:sizeof mat atIndex:1];
        [layer setVertexBytes:quad length:sizeof quad atIndex:0];
        [layer setScissorRect:MTLScissorRect{(layoutCase==179 || layoutCase==186) ? 7u:8u,7,65,48}];
        auto tex=sharedTexture(d,8,8);
        unsigned pixels[64];
        for(unsigned j=0;j<64;j++) pixels[j]=0x80102030u+((j&15)<<8);
        if (sameEncoder) for (unsigned j=0;j<64;j++) pixels[j]=0x80102030u;
        if (mask) for (unsigned j=0;j<64;j++) pixels[j]=0xff000000u|(j*3u)<<16;
        [tex replaceRegion:MTLRegionMake2D(0,0,8,8) mipmapLevel:0 withBytes:pixels bytesPerRow:32];
        [layer setFragmentTexture:tex atIndex:0];
        auto *ss=[MTLSamplerDescriptor new];
        ss.minFilter=ss.magFilter=MTLSamplerMinMagFilterLinear;
        [layer setFragmentSamplerState:[d newSamplerStateWithDescriptor:ss] atIndex:0];
        [layer drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:6 indexType:MTLIndexTypeUInt16
                         indexBuffer:ib indexBufferOffset:0];
        [layer endEncoding];
    }
    if (owner) memcpy((char*)owner+16,points,sizeof points);
    if (mixed) {
        auto after=[cb blitCommandEncoder];
        [after fillBuffer:stream range:NSMakeRange(0,16384) value:0xdd];
        [after endEncoding];
        assert(*(uint8_t *)stream.contents==0);
    }
    if (layoutCase==87) {
        MTLRenderPassDescriptor *other=[p copy];
        ((MTLRenderPassDescriptor *)other).colorAttachments[0].slice=0;
        auto mid=[cb renderCommandEncoderWithDescriptor:other];
        [mid setRenderPipelineState:state];
        [mid setVertexBytes:points length:sizeof points atIndex:3];
        float blue[]={0,0,1,1};
        [mid setFragmentBytes:blue length:16 atIndex:2];
        [mid drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];[mid endEncoding];
    }
    if (mode==18 || mode==19 || mode==52) {
        p.colorAttachments[0].loadAction=MTLLoadActionLoad;
        auto later=[cb renderCommandEncoderWithDescriptor:p];
        [later setRenderPipelineState:mode==52 ? pipeline(d,lib,@"positionForApp",@"nonlinear",nil,false):state];
        float points[]={-.5f,-.5f,.5f,-.5f,-.5f,.5f,.5f,.5f};
        [later setVertexBytes:points length:sizeof points atIndex:3];
        f[0]=.875f;
        [later setFragmentBytes:f length:16 atIndex:2];
        [later drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:6 indexType:MTLIndexTypeUInt16
                         indexBuffer:ib indexBufferOffset:0];
        [later endEncoding];
    }
    if (layoutCase==83) {
        auto src=dst;
        dst=makePrivate(w,h);
        p.colorAttachments[0].texture=dst;
        auto next=[cb renderCommandEncoderWithDescriptor:p];
        [next setRenderPipelineState:state];
        float mat[16]={2.f/w,0,0,0,0,-2.f/h,0,0,0,0,1,0,-1,1,0,1};
        float v[]={0,0,0,0,float(w),0,1,0,0,float(h),0,1,float(w),float(h),1,1};
        [next setVertexBytes:mat length:sizeof mat atIndex:1];
        [next setVertexBytes:v length:sizeof v atIndex:0];
        [next setFragmentTexture:src atIndex:0];
        auto sampler=[MTLSamplerDescriptor new];
        [next setFragmentSamplerState:[d newSamplerStateWithDescriptor:sampler] atIndex:0];
        [next drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:6 indexType:MTLIndexTypeUInt16
                         indexBuffer:ib indexBufferOffset:0];
        [next endEncoding];
    }
    [cb commit];[cb waitUntilCompleted];assert(cb.status==MTLCommandBufferStatusCompleted);
    if (mixed) assert(((const uint8_t *)stream.contents)[16]==0xdd);
    if (layoutCase==20 || layoutCase==102 || (layoutCase>=108 && layoutCase<=111)) {
        unsigned colour=0;
        [p.colorAttachments[1].texture getBytes:&colour bytesPerRow:4
            fromRegion:MTLRegionMake2D(w/2,h/2,1,1) mipmapLevel:layoutCase==102];
        if (layoutCase!=112)
            assert(colour==((layoutCase>=109 && layoutCase<=111) ? 0xffff0000:0xff00ff00));
        if (layoutCase==111) {
            [p.colorAttachments[2].texture getBytes:&colour bytesPerRow:4
                fromRegion:MTLRegionMake2D(w/2,h/2,1,1) mipmapLevel:0];
            assert(colour==0xff0000ff);
        }
    }
    if (privateTarget) {
        auto visible=make(d,w,h);
        auto final=[queue commandBuffer];
        auto read=[final blitCommandEncoder];
        id<MTLBuffer> guard=nil;
        if (sub) {
            NSUInteger row=dst.width*4, size=row*dst.height;
            guard=[d newBufferWithLength:size options:MTLResourceStorageModeShared];
            [read copyFromTexture:dst sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
                sourceSize:MTLSizeMake(dst.width,dst.height,1) toBuffer:guard destinationOffset:0
                destinationBytesPerRow:row destinationBytesPerImage:size];
        }
        [read copyFromTexture:dst sourceSlice:slice sourceLevel:mip sourceOrigin:MTLOriginMake(0,0,0)
            sourceSize:MTLSizeMake(w,h,1) toTexture:visible destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0,0,0)];
        [read endEncoding];[final commit];[final waitUntilCompleted];
        assert(final.status==MTLCommandBufferStatusCompleted);
        if (arrayPrefix && (layoutCase&1)) {
            // The legacy producer must also reach the disjoint base slice.
            unsigned v=((uint32_t *)guard.contents)[dst.width*(dst.height/2)+dst.width/2];
            assert((v&0xff0000)>0xca0000 && !(v&0xffff));
        } else if (sub) for (NSUInteger k=0;k<dst.width*dst.height;k++) assert(((uint32_t *)guard.contents)[k]==0xa7a7a7a7);
        dst=visible;
    }
    if (planes) {
        std::vector<unsigned> px(w*h);
        std::vector<uint8_t> y(w*h),uv(w*h*2);
        [dst getBytes:y.data() bytesPerRow:w fromRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0];
        [p.colorAttachments[1].texture getBytes:uv.data() bytesPerRow:w*2
             fromRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0];
        for (unsigned i=0;i<w*h;i++) px[i]=y[i]|unsigned(uv[2*i])<<8|unsigned(uv[2*i+1])<<16;
        assert(px[0]!=px[w*5+10] && px[w*5+10]!=px[w*55+10]);
        return px;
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
        mode==34 ? MTLPixelFormatR16Float:mode==35 ? MTLPixelFormatRG16Float:
        mode==36 ? MTLPixelFormatRGBA8Unorm_sRGB:mode==37 ? MTLPixelFormatBGRA8Unorm_sRGB:
        mode==38 ? MTLPixelFormatRGB10A2Unorm:mode==39 ? MTLPixelFormatBGR10A2Unorm:
        mode==28 || mode==40 ? MTLPixelFormatRGBA8Unorm:MTLPixelFormatRGBA16Float;
    unsigned cpp=mode==22 ? 1:mode==23 || mode==34 ? 2:mode==28 || (mode>=35 && mode<=40) ? 4:8;
    const unsigned w=64,h=cpp==8 ? 981:64;
    NSError *error=nil;
    NSString *src=@"#include <metal_stdlib>\nusing namespace metal;\n"
        "struct O {float4 p [[position]]; float4 c; float2 uv;};\n"
        "struct A {float2 p [[attribute(0)]];float4 c [[attribute(1)]];};\n"
        "vertex O appVS(A a [[stage_in]]) {return {float4(a.p,0,1),a.c,a.p};}\n"
        "fragment float4 appFS(O v [[stage_in]], constant float4 &k [[buffer(0)]]) {return v.c*k;}\n"
        "fragment half4 appHalf(O v [[stage_in]], constant float4 &k [[buffer(0)]]) {return half4(v.c*k);}\n"
        "fragment float appR(O v [[stage_in]]) {return v.c.r;}\n"
        "fragment float2 appRG(O v [[stage_in]]) {return v.c.rg;}\n";
    auto lib=[d newLibraryWithSource:src options:nil error:&error];assert(lib);
    auto *layout=[MTLVertexDescriptor vertexDescriptor];
    layout.attributes[0].format=MTLVertexFormatHalf2;
    layout.attributes[1].format=MTLVertexFormatUChar4Normalized;
    layout.attributes[1].offset=4;
    layout.layouts[0].stride=8;
    auto ps=pipeline(d,lib,@"appVS",mode==22 || mode==34 ? @"appR":mode==23 || mode==35 ? @"appRG":mode==64 ? @"appHalf":@"appFS",
                     layout,mode==25,0,mode==26 ? 16:mode,fmt);
    auto dst=make(d,w,h,fmt);
    auto *pass=[MTLRenderPassDescriptor new];
    auto *a=pass.colorAttachments[0];
    a.texture=dst;
    a.loadAction=MTLLoadActionClear;
    a.clearColor=mode>=36 ? MTLClearColorMake(0,0,1,1):MTLClearColorMake(.25,.5,.125,1);
    a.storeAction=MTLStoreActionStore;
    auto cb=[[d newCommandQueue] commandBuffer];
    auto enc=[cb renderCommandEncoderWithDescriptor:pass];
    [enc setRenderPipelineState:ps];
    struct V {_Float16 x,y;unsigned color;};
    const V v[]={{-1,-1,0xff00ffff},{1,-1,0xff00ffff},{-1,1,0xff00ffff},{1,1,0xff00ffff}};
    [enc setVertexBytes:v length:sizeof v atIndex:0];
    float values[]={1.75f,-.5f,.25f,.5f};
    if (mode>=36 && mode<=40) {values[0]=.25f;values[1]=.75f;values[3]=1;}
    if (cpp>=4 && mode!=35) [enc setFragmentBytes:values length:sizeof values atIndex:0];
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
static std::vector<unsigned> systemPair(id<MTLDevice> dev,NSString *path,bool fixed=false,int layout=-1,unsigned reductions=0,unsigned plane=0) {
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
    bool halfInput=layout>=3;
    if (halfInput) layout-=3;
    if (plane) {
        auto code=@"#include <metal_stdlib>\nusing namespace metal;\nfragment float4 solid(){return float4(1,0,0,1);}";
        fs=[dev newLibraryWithSource:code options:nil error:nil];assert(fs);
    }
    auto ps=plane ? pipeline(dev,vs,plane==2 ? @"uber_vertex":@"plane__vertex",@"solid",nil,false,0,0,MTLPixelFormatBGRA8Unorm,fs):
        halfInput ? pipeline(dev,vs,@"fixed_vert_lph_gen",@"fixed_frag_lph_cph",nil,false,33):
        layout>=0 ? pipeline(dev,vs,@"fixed_vert_lpf_gen",@"fixed_frag_lpf_cpf",nil,false,33):
        fixed ? pipeline(dev,vs,@"fixed_vert_lpf_spc",@"fixed_frag_lpf_cpf",desc,false,reductions==2 ? 92:reductions ? 82:33):
        pipeline(dev,vs,@"std_vert0_lpf",@"SimpleColorFragment",desc,false,0,0,MTLPixelFormatBGRA8Unorm,fs);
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
    if (plane) {
        float globals[128]={2,0,0,2,-1,-1,0};
        [enc setVertexBytes:globals length:sizeof globals atIndex:0];
        if (plane==2) {
            uint16_t config[16]{};config[8]=7;
            [enc setVertexBytes:config length:sizeof config atIndex:6];
            [enc setVertexBytes:globals length:sizeof globals atIndex:1];
        }
    } else if (layout>=0) {
        // QuartzCore's dynamic layout byte selects a different vertex
        // stride. All layouts draw the same red quad with the same PSO constants.
        uint8_t params[]={0,0,(uint8_t)layout,1};
        uint8_t records[4*48]{};
        _Float16 red[]={1,0,0,1};
        for (unsigned i=0;i<4;i++) {
            auto *record=records+i*(layout ? 16:48);
            memcpy(record,v+8*i,layout ? 8:16);
            if (layout==2) {
                const uint32_t color=0xff0000ff;
                memcpy(record+12,&color,4);
            } else memcpy(record+(layout ? 8:32),red,8);
        }
        [enc setVertexBytes:params length:sizeof params atIndex:0];
        [enc setVertexBytes:records length:sizeof records atIndex:1];
    } else [enc setVertexBytes:v length:sizeof v atIndex:0];
    [enc setVertexBytes:mat length:sizeof mat atIndex:2];
    [enc setVertexBytes:mat length:16 atIndex:3];
    if (plane) {
        uint16_t ix[]={0,1,2,2,3,0};
        auto indices=[dev newBufferWithBytes:ix length:sizeof ix options:MTLResourceStorageModeShared];
        [enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:6 indexType:MTLIndexTypeUInt16 indexBuffer:indices indexBufferOffset:0];
    } else [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    [enc endEncoding];[cb commit];[cb waitUntilCompleted];assert(cb.status==MTLCommandBufferStatusCompleted);
    std::vector<unsigned> out(64*64);
    [dst getBytes:out.data() bytesPerRow:256 fromRegion:MTLRegionMake2D(0,0,64,64) mipmapLevel:0];
    return out;
}
// One command buffer holding COUNT encoders. SnapMetal 8fe64cb keeps every
// pass of a command in encoder order (4096 at most) and Guoguang eaa3489
// reports a full access list as such. Neither replays a queue that is merely
// long. Each kind changes one dependency, so a refusal has a single cause.
enum Queue {SharedTarget,PrivateTarget,SampleChain,SideOutputs,Unsupported,Uploads,SideBuffers,SideWrites,
            AfterEvent,AfterCompute,AfterBlit,Writable,Dense,Large,Frames};
static std::vector<unsigned> queued(id<MTLDevice> d,Queue kind,unsigned count) {
    const unsigned w=kind>=Large ? 2048:128,h=kind>=Large ? 1920:120;
    NSError *error=nil;
    auto lib=[d newLibraryWithSource:@"#include <metal_stdlib>\nusing namespace metal;\n"
        "vertex float4 at(uint i [[vertex_id]],device const float2 *v [[buffer(3)]]) {return float4(v[i],0,1);}\n"
        "fragment float4 flat(constant float4 &c [[buffer(2)]]) {return c*float4(0.5,1,0.25,1)+float4(0,0.125,0,0);}\n"
        "vertex float4 holding(uint i [[vertex_id]],device const float2 *v [[buffer(3)]],device float2 *a [[buffer(10)]],\n"
        "  device float2 *b [[buffer(11)]],device float2 *c [[buffer(12)]]) {return float4(v[i],0,1+0*(a[0].x+b[0].x+c[0].x));}\n"
        "fragment float4 curved(constant float4 &c [[buffer(2)]]) {return sin(c);}\n"
        "fragment float4 copied(float4 p [[position]],texture2d<float,access::read> t [[texture(0)]]) {return t.read(uint2(p.xy));}\n"
        "kernel void touch(device uint *p [[buffer(0)]]) {p[0]=7;}\n"
        options:nil error:&error];
    if (!lib) NSLog(@"%@",error);
    assert(lib);
    auto flat=pipeline(d,lib,@"at",@"flat",nil,false),curved=pipeline(d,lib,@"at",@"curved",nil,false),
         copied=pipeline(d,lib,@"at",@"copied",nil,false),
         wide=pipeline(d,lib,@"at",@"curved",nil,false,0,111),holding=pipeline(d,lib,@"holding",@"curved",nil,false);
    auto hidden=[&](unsigned dx,unsigned dy) {
        auto *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                    width:dx height:dy mipmapped:NO];
        td.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget;
        td.storageMode=MTLStorageModePrivate;
        auto t=[d newTextureWithDescriptor:td];assert(t);return t;
    };
    auto queue=[d newCommandQueue];
    id<MTLTexture> dst=kind==SharedTarget || kind==SideBuffers || kind==SideWrites ? sharedTexture(d,w,h):hidden(w,h);
    {
        // A known background for every partial draw and later LOAD.
        auto back=[d newBufferWithLength:w*h*4 options:MTLResourceStorageModeShared];
        memset(back.contents,0x38,w*h*4);
        auto pre=[queue commandBuffer];auto copy=[pre blitCommandEncoder];
        [copy copyFromBuffer:back sourceOffset:0 sourceBytesPerRow:w*4 sourceBytesPerImage:w*h*4
            sourceSize:MTLSizeMake(w,h,1) toTexture:dst destinationSlice:0 destinationLevel:0
            destinationOrigin:MTLOriginMake(0,0,0)];
        [copy endEncoding];[pre commit];[pre waitUntilCompleted];
        assert(pre.status==MTLCommandBufferStatusCompleted);
        usleep(20000);
    }
    auto cb=[queue commandBuffer];
    // A staircase of four-pixel bars, 60 per row. Two pixels of each step
    // are written by exactly two neighbors, so swapping or losing either
    // one stays visible however many encoders follow.
    auto quad=[&](id<MTLRenderCommandEncoder> e,unsigned i) {
        float x=-1+(i%60)/32.f,y=-1+.4f*(i/60);
        float v[]={x,y,x+.0625f,y,x,y+.4f,x+.0625f,y+.4f};
        [e setVertexBytes:v length:sizeof v atIndex:3];
        float c[]={float((i*37)%64)/64,float((i*23)%32)/64,float((i*11)%64)/64,1};
        [e setFragmentBytes:c length:sizeof c atIndex:2];
        [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    };
    auto pass=[](id<MTLTexture> t,bool clear,unsigned i) {
        auto *p=[MTLRenderPassDescriptor new];
        auto *a=p.colorAttachments[0];
        a.texture=t;a.loadAction=clear ? MTLLoadActionClear:MTLLoadActionLoad;a.storeAction=MTLStoreActionStore;
        a.clearColor=MTLClearColorMake((i%5)*.25,(i%3)*.5,(i%2),1);
        return p;
    };
    const float full[]={-1,-1,1,-1,-1,1,1,1};
    id<MTLTexture> last=dst;
    if (kind==AfterEvent) {
        auto event=[d newEvent];assert(event);
        [cb encodeSignalEvent:event value:1];
    }
    if (kind==AfterCompute) {
        auto ps=[d newComputePipelineStateWithFunction:[lib newFunctionWithName:@"touch"] error:&error];assert(ps);
        auto e=[cb computeCommandEncoder];
        [e setComputePipelineState:ps];
        [e setBuffer:[d newBufferWithLength:64 options:MTLResourceStorageModeShared] offset:0 atIndex:0];
        [e dispatchThreadgroups:MTLSizeMake(1,1,1) threadsPerThreadgroup:MTLSizeMake(1,1,1)];[e endEncoding];
    }
    if (kind==AfterBlit) {
        auto copy=[cb blitCommandEncoder];
        [copy copyFromTexture:hidden(w,h) sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
            sourceSize:MTLSizeMake(w,h,1) toTexture:hidden(w,h) destinationSlice:0 destinationLevel:0
            destinationOrigin:MTLOriginMake(0,0,0)];
        [copy endEncoding];
    }
    for (unsigned i=0;i<count;i++) {
        const bool end=i+1==count;
        if (kind==SampleChain) {
            // Nested frames. Every image reads the one written just before.
            auto next=hidden(w,h);
            auto e=[cb renderCommandEncoderWithDescriptor:pass(next,true,i)];
            [e setRenderPipelineState:copied];
            [e setVertexBytes:full length:sizeof full atIndex:3];
            [e setFragmentTexture:last atIndex:0];
            [e setScissorRect:MTLScissorRect{1,1,w-2-(i%50),h-2-(i%50)}];
            [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
            [e endEncoding];last=next;continue;
        }
        if (kind==Uploads && !(i&1) && !end) {
            auto image=hidden(w,h);
            auto src=[d newBufferWithLength:512*h options:MTLResourceStorageModeShared];
            for (unsigned k=0;k<w*h;k++) ((uint32_t *)src.contents)[k]=0xff000000u|(k*0x010305u+i*0x111111u);
            auto copy=[cb blitCommandEncoder];
            [copy copyFromBuffer:src sourceOffset:0 sourceBytesPerRow:512 sourceBytesPerImage:512*h
                sourceSize:MTLSizeMake(w,h,1) toTexture:image destinationSlice:0 destinationLevel:0
                destinationOrigin:MTLOriginMake(0,0,0)];
            [copy endEncoding];last=image;continue;
        }
        if (kind==Uploads) {
            auto e=[cb renderCommandEncoderWithDescriptor:pass(dst,false,i)];
            [e setRenderPipelineState:end && !(i&1) ? flat:copied];
            if (end && !(i&1)) {quad(e,i);[e endEncoding];continue;}
            [e setVertexBytes:full length:sizeof full atIndex:3];
            [e setFragmentTexture:last atIndex:0];
            [e setScissorRect:MTLScissorRect{i%40,i%30,60,50}];
            [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
            [e endEncoding];continue;
        }
        // A new image each time, so every pass stores a whole frame.
        if (kind==Frames) dst=hidden(w,h);
        const bool side=kind==SideOutputs || kind==SideBuffers || kind==SideWrites || kind==Writable;
        if (side && !end) {
            // Unsupported passes into unrelated images. Only the last,
            // convertible pass must learn that none of them touches DST.
            auto *p=pass(hidden(w,h),true,i);
            if (kind==SideOutputs) for (unsigned k=1;k<3;k++) {
                p.colorAttachments[k].texture=hidden(w,h);
                p.colorAttachments[k].loadAction=MTLLoadActionLoad;
                p.colorAttachments[k].storeAction=MTLStoreActionStore;
            }
            auto e=[cb renderCommandEncoderWithDescriptor:p];
            [e setRenderPipelineState:kind==SideOutputs ? wide:kind==SideWrites ? holding:curved];
            if (kind==SideBuffers || kind==SideWrites) for (unsigned k=0;k<3;k++)
                [e setVertexBuffer:[d newBufferWithBytes:full length:sizeof full options:MTLResourceStorageModeShared]
                            offset:0 atIndex:10+k];
            if (kind==Writable) {
                // The usage alone hides what a legacy draw may write.
                auto *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:16 height:16 mipmapped:NO];
                td.usage=MTLTextureUsageShaderRead|MTLTextureUsageShaderWrite;td.storageMode=MTLStorageModePrivate;
                [e setFragmentTexture:[d newTextureWithDescriptor:td] atIndex:0];
            }
            quad(e,i);[e endEncoding];continue;
        }
        auto e=[cb renderCommandEncoderWithDescriptor:pass(dst,(!i || kind==Frames) && !side && (kind<AfterEvent || kind>AfterBlit),i)];
        [e setRenderPipelineState:kind==Unsupported && i==count/2 ? curved:flat];
        if (kind==SideBuffers || kind==SideWrites) {
            // Copied geometry from the ordinary allocator, not inline data.
            float v[]={-.5f,-.5f,.5f,-.5f,-.5f,.5f,.5f,.5f},c[]={.75f,.5f,.25f,1};
            [e setVertexBuffer:[d newBufferWithBytes:v length:sizeof v options:MTLResourceStorageModeShared] offset:0 atIndex:3];
            [e setFragmentBytes:c length:sizeof c atIndex:2];
            [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
        } else {
            const float unused[4]={};
            if (kind==Dense) for (unsigned k=0;k<200;k++) [e setFragmentBytes:unused length:sizeof unused atIndex:7];
            quad(e,i);
        }
        [e endEncoding];
    }
    if (kind==SampleChain) dst=last;
    [cb commit];
    queueRecord[0]=firstReason;queueRecord[1]=dependencyBits;queueRecord[2]=firstPipeline;queueRecord[3]=trackingLost;queueRecord[4]=inputKinds;queueRecord[5]=costs[14]>>12;
    [cb waitUntilCompleted];
    assert(cb.status==MTLCommandBufferStatusCompleted);
    auto out=[d newBufferWithLength:w*h*4 options:MTLResourceStorageModeShared];
    auto final=[queue commandBuffer];auto read=[final blitCommandEncoder];
    [read copyFromTexture:dst sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
        sourceSize:MTLSizeMake(w,h,1) toBuffer:out destinationOffset:0 destinationBytesPerRow:w*4 destinationBytesPerImage:w*h*4];
    [read endEncoding];[final commit];[final waitUntilCompleted];
    assert(final.status==MTLCommandBufferStatusCompleted);
    usleep(10000);
    std::vector<unsigned> px(w*h);
    memcpy(px.data(),out.contents,w*h*4);
    return px;
}
// REPORT prints an older revision without judging its route. Pixels must
// match in both cases: a slow path is not allowed to be a wrong path.
static void queues(id<MTLDevice> overlay,bool report) {
    static const char *names[]={"shared","private","sample","sideoutputs","unsupported","uploads",
        "sidebuffers","sidewrites","afterevent","aftercompute","afterblit","writable","dense","large","frames"};
    // FIRST has the cause in its low byte and its detail above. LOST keeps
    // the first untracked prefix, even if another cause came before it.
    struct Case {Queue kind;unsigned count,fail,gpu,cpu,first,lost;};
    std::vector<Case> all;
    for (unsigned n:{5,7,8,9,16,17,40}) for (Queue k:{SharedTarget,PrivateTarget,SampleChain,SideOutputs,Unsupported,Uploads,SideBuffers,SideWrites})
    {
        unsigned gpu=k==Uploads ? (n+1)/2:k==Unsupported ? n/2:k==SideOutputs || k==SideBuffers || k==SideWrites ? 1:n;
        bool mix=k==Unsupported || k==SideOutputs || k==SideBuffers || k==SideWrites;
        // sin() is only refused at its draw, as a traced fragment stage.
        all.push_back({k,n,0,gpu,mix ? n-gpu:0,k==SideOutputs ? 1u:mix ? 0x3806u:0u,0});
    }
    // One command per refusal. The bounds themselves stay conservative.
    all.push_back({SharedTarget,256,0,256,0,0,0});
    all.push_back({SharedTarget,257,0,0,257,0x0104,0});
    all.push_back({Dense,20,0,20,0,0,0});
    all.push_back({Dense,30,0,0,30,0x0204,0});
    all.push_back({SideOutputs,171,0,1,170,1,0});
    all.push_back({SideOutputs,180,0,0,180,1,9});
    // 540 buffers a prefix only reads need no table. Written ones do.
    all.push_back({SideBuffers,180,0,1,179,0x3806,0});
    all.push_back({SideWrites,180,0,0,180,0x3806,0});
    all.push_back({Writable,4,0,0,4,0x3806,11});
    all.push_back({AfterCompute,3,0,0,3,0x0504,5});
    all.push_back({AfterEvent,3,0,0,3,0x0604,6});
    all.push_back({AfterBlit,3,0,0,3,0x0704,7});
    all.push_back({Large,3,0,3,0,0,0});
    // Only touched pixels wait for the store. Whole frames still have a bound.
    all.push_back({Large,20,0,20,0,0,0});
    all.push_back({Frames,8,0,8,0,0,0});
    all.push_back({Frames,10,0,8,2,0x0e06,14});
    // A failed transfer replays only what depends on it, exactly once.
    all.push_back({PrivateTarget,16,12,11,5,0x0f06,0});
    all.push_back({SampleChain,16,1,0,16,0x0f06,0});
    all.push_back({SampleChain,40,9,8,32,0x0f06,0});
    for (auto &c:all) @autoreleasepool {
        auto a=queued(agx,c.kind,c.count);
        calls=0;failAt=c.fail;firstReason=firstPipeline=dependencyBits=trackingLost=inputKinds=0;
        for (auto &v:routeAudit) v.store(0);
        for (auto &v:stores) v.store(0);
        auto b=queued(overlay,c.kind,c.count);
        for (int i=0;i<200 && routeAudit[1]+routeAudit[2]<routeAudit[0];i++) usleep(1000);
        failAt=0;
        unsigned wrong=0,peak=0;
        for (size_t i=0;i<a.size();i++) for (unsigned s=0;s<32;s+=8) {
            unsigned e=abs(int((a[i]>>s)&255)-int((b[i]>>s)&255));
            peak=std::max(peak,e);wrong+=e>1;
        }
        fprintf(stderr,"QUEUE %-11s encoders=%u fail=%u gpu=%u done=%u cpu=%u first=%04x denied=%04x shader=%04x lost=%u wrong=%u peak=%u\n",
                names[c.kind],c.count,c.fail,routeAudit[0].load(),routeAudit[1].load(),routeAudit[4].load(),
                queueRecord[0],queueRecord[1],queueRecord[2],queueRecord[3],wrong,peak);
        assert(!wrong);
        if (report) continue;
        assert(routeAudit[0]==c.gpu && routeAudit[1]==c.gpu && !routeAudit[2] && routeAudit[4]==c.cpu);
        assert(queueRecord[0]==c.first && queueRecord[3]==c.lost);
        // An unsupported shader keeps its own code beside any queue cause.
        assert(!!queueRecord[2]==(c.kind==SideOutputs));
    }
}
// The r30c field shape: unsupported passes into one shared target, then an
// opaque textured quad over it. Only the owner of the quad's geometry, or
// what the prefix can reach, changes. Guoguang's eaa3489 likewise judges a
// buffer by its actual pages and not by the call that made it.
enum Input {Inline,Copied,Managed,Mirror,Touched,Unaligned,Transferred,ReadOnly,MirrorIndex,
            // Memory reachable by the prefix. None of these may be read early.
            TargetPages,RemappedTarget,PrefixPages,PrefixBuffer,SourcePages,RemappedSource,
            // The owner has already unmapped its pages: nothing to compare.
            Unmapped};
enum Place {SameTarget,ClearedTarget,ClearedPrivate,SecondView,StandalonePrivate};
static std::vector<unsigned> inputs(id<MTLDevice> d,Input kind,unsigned prefix,unsigned binds,bool noCopyPrefix,Place place) {
    const unsigned n=128;
    const size_t page=16384;
    NSError *error=nil;
    auto lib=[d newLibraryWithSource:@"#include <metal_stdlib>\nusing namespace metal;\n"
        "struct Out {float4 p [[position]];float2 t;};\n"
        "vertex float4 at(uint i [[vertex_id]],device const float2 *v [[buffer(3)]]) {return float4(v[i],0,1);}\n"
        "fragment float4 curved(constant float4 &c [[buffer(2)]]) {return sin(c);}\n"
        "fragment float4 holding(constant float4 &c [[buffer(2)]],device float4 *held [[buffer(21)]]) {return sin(c+held[0].x*0);}\n"
        "vertex Out placed(uint i [[vertex_id]],device const float4 *v [[buffer(3)]]) {return {float4(v[i].xy,0,1),v[i].zw};}\n"
        "fragment float4 window(Out in [[stage_in]],texture2d<float> t [[texture(0)]],sampler s [[sampler(0)]]) {return t.sample(s,in.t);}\n"
        options:nil error:&error];
    if (!lib) NSLog(@"%@",error);
    assert(lib);
    // Slot 21 is declared writable, so whatever is bound there may change.
    auto curved=pipeline(d,lib,@"at",kind>=PrefixPages && kind<=RemappedSource ? @"holding":@"curved",nil,false),window=pipeline(d,lib,@"placed",@"window",nil,false);
    auto dst=sharedTexture(d,n,n),src=sharedTexture(d,n,n);
    std::vector<unsigned> px(n*n,0x38383838);
    [dst replaceRegion:MTLRegionMake2D(0,0,n,n) mipmapLevel:0 withBytes:px.data() bytesPerRow:n*4];
    for (unsigned i=0;i<n*n;i++) px[i]=0xff000000u|(i*0x010305u);
    [src replaceRegion:MTLRegionMake2D(0,0,n,n) mipmapLevel:0 withBytes:px.data() bytesPerRow:n*4];
    // Pixels 16...96 by 8...72. No draw touches the rows from 112 down.
    const float x0=-.75f,x1=.5f,y0=.875f,y1=-.125f;
    // One texel per pixel, so nearest sampling has no ties to round.
    const float v[]={x0,y1,0,.5f,x1,y1,.625f,.5f,x0,y0,0,0,x1,y0,.625f,0};
    const uint16_t ix[]={0,1,2,2,1,3};
    auto fresh=[&](size_t bytes) {
        mach_vm_address_t p=0;
        assert(mach_vm_allocate(mach_task_self(),&p,bytes,VM_FLAGS_ANYWHERE)==KERN_SUCCESS);
        return (char *)p;
    };
    // Real no-copy buffers over PTR. AGX requires whole pages.
    auto wrap=[&](void *ptr,size_t bytes) {
        auto b=[d newBufferWithBytesNoCopy:ptr length:bytes options:MTLResourceStorageModeShared deallocator:nil];
        assert(b);return b;
    };
    auto surface=[&](id<MTLTexture> t,bool remap) {
        assert(IOSurfaceGetAllocSize(t.iosurface)>=n*n*4 && IOSurfaceGetBytesPerRow(t.iosurface)==n*4);
        auto base=(mach_vm_address_t)IOSurfaceGetBaseAddress(t.iosurface),at=mach_vm_address_t(0);
        if (!remap) return (char *)base;
        vm_prot_t now=0,most=0;
        assert(mach_vm_remap(mach_task_self(),&at,n*n*4,0,VM_FLAGS_ANYWHERE,mach_task_self(),base,FALSE,
                             &now,&most,VM_INHERIT_NONE)==KERN_SUCCESS && at!=base);
        return (char *)at;
    };
    id<MTLBuffer> vertices=nil,indices=[d newBufferWithBytes:ix length:sizeof ix options:MTLResourceStorageModeShared],shown=nil;
    size_t offset=0;
    char *own=nullptr;
    if (kind==Copied || kind==MirrorIndex || kind==PrefixBuffer)
        vertices=[d newBufferWithBytes:v length:sizeof v options:MTLResourceStorageModeShared];
    if (kind==PrefixBuffer) shown=vertices;
    if (kind==Managed) {
        // AGX accepts this mode on a discrete GPU only.
        auto mode=d==agx ? MTLResourceStorageModeShared:MTLResourceStorageModeManaged;
        vertices=[d newBufferWithLength:page options:mode];
        memcpy(vertices.contents,v,sizeof v);
        if (d!=agx) [vertices didModifyRange:NSMakeRange(0,sizeof v)];
    }
    if (kind==Mirror || kind==Touched) {
        own=fresh(page);vertices=wrap(own,page);
        // Written after creation: a shadow must not serve the old bytes.
        memcpy(kind==Touched ? (char *)vertices.contents:own,v,sizeof v);
    }
    if (kind==Unaligned) {
        own=fresh(page);offset=64;
        memcpy(own+128,v,sizeof v);
        vertices=d==agx ? [d newBufferWithBytes:own+64 length:1024 options:MTLResourceStorageModeShared]:wrap(own+64,1024);
    }
    if (kind==ReadOnly) {
        own=fresh(page);memcpy(own,v,sizeof v);
        assert(mach_vm_protect(mach_task_self(),(mach_vm_address_t)own,page,FALSE,VM_PROT_READ)==KERN_SUCCESS);
        vertices=d==agx ? [d newBufferWithBytes:own length:page options:MTLResourceStorageModeShared]:wrap(own,page);
    }
    if (kind==Transferred) {
        auto *p=fresh(page);
        vertices=[d newBufferWithBytesNoCopy:p length:page options:MTLResourceStorageModeShared
                                 deallocator:^(void *q,NSUInteger count) {mach_vm_deallocate(mach_task_self(),(mach_vm_address_t)q,count);}];
        assert(vertices);memcpy(vertices.contents,v,sizeof v);
    }
    if (kind==Unmapped) {
        // Only XCM's own copy is left, as after CoreAnimation's release.
        own=fresh(page);
        if (d==agx) vertices=[d newBufferWithBytes:v length:sizeof v options:MTLResourceStorageModeShared];
        else {
            vertices=wrap(own,page);memcpy(vertices.contents,v,sizeof v);
            assert(mach_vm_deallocate(mach_task_self(),(mach_vm_address_t)own,page)==KERN_SUCCESS);
        }
    }
    if (kind==MirrorIndex) {
        own=fresh(page);memcpy(own,ix,sizeof ix);indices=wrap(own,page);
    }
    if (kind==TargetPages || kind==RemappedTarget) {
        // Geometry kept in the last rows of the target's own memory.
        auto *p=surface(dst,kind==RemappedTarget);
        offset=120*n*4;memcpy(p+offset,v,sizeof v);
        vertices=wrap(p,n*n*4);
    }
    if (kind==PrefixPages) {
        shown=[d newBufferWithLength:page options:MTLResourceStorageModeShared];
        memcpy(shown.contents,v,sizeof v);
        vertices=wrap(shown.contents,page);
    }
    if (kind==SourcePages || kind==RemappedSource) shown=wrap(surface(src,kind==RemappedSource),n*n*4);
    auto queue=[d newCommandQueue];
    auto *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:n height:n mipmapped:NO];
    td.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget;td.storageMode=MTLStorageModePrivate;
    auto hidden=[d newTextureWithDescriptor:td];
    auto move=[&](id<MTLTexture> t,id<MTLBuffer> b,bool out) {
        auto cb=[queue commandBuffer];auto e=[cb blitCommandEncoder];
        if (out) [e copyFromTexture:t sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0) sourceSize:MTLSizeMake(n,n,1)
                    toBuffer:b destinationOffset:0 destinationBytesPerRow:n*4 destinationBytesPerImage:n*n*4];
        else [e copyFromBuffer:b sourceOffset:0 sourceBytesPerRow:n*4 sourceBytesPerImage:n*n*4 sourceSize:MTLSizeMake(n,n,1)
                     toTexture:t destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0,0,0)];
        [e endEncoding];[cb commit];[cb waitUntilCompleted];assert(cb.status==MTLCommandBufferStatusCompleted);
        usleep(10000);
    };
    auto pixels=[d newBufferWithLength:n*n*4 options:MTLResourceStorageModeShared];
    memset(pixels.contents,0x38,n*n*4);move(hidden,pixels,false);
    auto cb=[queue commandBuffer];
    auto *p=[MTLRenderPassDescriptor new];
    auto *a=p.colorAttachments[0];
    a.texture=dst;a.loadAction=MTLLoadActionLoad;a.storeAction=MTLStoreActionStore;
    for (unsigned i=0;i<prefix;i++) {
        auto e=[cb renderCommandEncoderWithDescriptor:p];
        [e setRenderPipelineState:curved];
        for (unsigned k=0;k<binds;k++)
            [e setVertexBuffer:[d newBufferWithLength:64 options:MTLResourceStorageModeShared] offset:0 atIndex:10+k];
        if (noCopyPrefix) [e setVertexBuffer:wrap(fresh(page),page) offset:0 atIndex:20];
        if (shown) [e setFragmentBuffer:shown offset:0 atIndex:21];
        float x=-1+i/16.f,w[]={x,0,x+.25f,0,x,1,x+.25f,1},c[]={i*.07f,.5f,1-i*.04f,1};
        [e setVertexBytes:w length:sizeof w atIndex:3];
        [e setFragmentBytes:c length:sizeof c atIndex:2];
        [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
        [e endEncoding];
    }
    // Where the last pass draws, relative to what the prefix has written.
    if (place==ClearedPrivate || place==StandalonePrivate) {
        a.texture=dst=hidden;
    }
    if (place==SecondView) {
        auto *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:n height:n mipmapped:NO];
        td.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget;td.storageMode=MTLStorageModeShared;
        a.texture=[d newTextureWithDescriptor:td iosurface:dst.iosurface plane:0];assert(a.texture);
    }
    if (place==ClearedTarget || place==ClearedPrivate) {
        a.loadAction=MTLLoadActionClear;a.clearColor=MTLClearColorMake(.25,.5,.75,1);
    }
    auto e=[cb renderCommandEncoderWithDescriptor:p];
    [e setRenderPipelineState:window];
    if (kind==Inline || kind==SourcePages || kind==RemappedSource) [e setVertexBytes:v length:sizeof v atIndex:3];
    else [e setVertexBuffer:vertices offset:offset atIndex:3];
    [e setFragmentTexture:src atIndex:0];
    [e setFragmentSamplerState:[d newSamplerStateWithDescriptor:[MTLSamplerDescriptor new]] atIndex:0];
    [e drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:6 indexType:MTLIndexTypeUInt16 indexBuffer:indices indexBufferOffset:0];
    [e endEncoding];
    [cb commit];
    queueRecord[0]=firstReason;queueRecord[1]=dependencyBits;queueRecord[2]=firstPipeline;queueRecord[3]=trackingLost;queueRecord[4]=inputKinds;queueRecord[5]=costs[14]>>12;
    [cb waitUntilCompleted];
    assert(cb.status==MTLCommandBufferStatusCompleted);
    usleep(10000);
    move(dst,pixels,true);
    memcpy(px.data(),pixels.contents,n*n*4);
    return px;
}
static void inputCases(id<MTLDevice> overlay,bool report) {
    static const char *names[]={"inline","copied","managed","mirror","touched","unaligned","transferred",
        "readonly","mirrorindex","targetpages","remaptarget","prefixpages","prefixbuffer","sourcepages","remapsource","unmapped"};
    struct Case {Input kind;unsigned prefix,binds;bool noCopyPrefix;unsigned fail;Place place;};
    std::vector<Case> all;
    for (int k=Inline;k<=Unmapped;k++) all.push_back({Input(k),3,0,false,0,SameTarget});
    // The prefix binds many buffers, or a no-copy one, or is long.
    for (Input k:{Copied,Mirror,Transferred}) {
        all.push_back({k,8,3,false,0,SameTarget});all.push_back({k,3,0,true,0,SameTarget});
        all.push_back({k,15,2,true,0,SameTarget});all.push_back({k,3,0,false,1,SameTarget});
        for (Place place:{ClearedTarget,ClearedPrivate,SecondView,StandalonePrivate}) all.push_back({k,3,0,false,0,place});
    }
    for (auto &c:all) @autoreleasepool {
        auto a=inputs(agx,c.kind,c.prefix,c.binds,c.noCopyPrefix,c.place);
        calls=0;failAt=c.fail;firstReason=firstPipeline=dependencyBits=trackingLost=inputKinds=0;
        for (auto &v:routeAudit) v.store(0);
        auto b=inputs(overlay,c.kind,c.prefix,c.binds,c.noCopyPrefix,c.place);
        for (int i=0;i<200 && routeAudit[1]+routeAudit[2]<routeAudit[0];i++) usleep(1000);
        failAt=0;
        unsigned wrong=0;
        for (size_t i=0;i<a.size();i++) for (unsigned s=0;s<32;s+=8)
            wrong+=abs(int((a[i]>>s)&255)-int((b[i]>>s)&255))>1;
        fprintf(stderr,"INPUT %-12s prefix=%u binds=%u nocopy=%u place=%u fail=%u gpu=%u done=%u cpu=%u first=%04x denied=%04x inputs=%x why=%x wrong=%u\n",
                names[c.kind],c.prefix,c.binds,c.noCopyPrefix,c.place,c.fail,routeAudit[0].load(),routeAudit[1].load(),
                routeAudit[4].load(),queueRecord[0],queueRecord[1],queueRecord[4],queueRecord[5],wrong);
        assert(!wrong);
        if (report) continue;
        const unsigned gpu=!c.fail && c.kind<TargetPages && c.place!=SecondView;
        assert(routeAudit[0]==gpu && routeAudit[1]==gpu && !routeAudit[2] && routeAudit[4]==c.prefix+1-gpu);
        assert(calls==int(gpu+!!c.fail));
        if (c.kind>=TargetPages) assert(queueRecord[1]&0x1010);
        // The exact cause, and never a guess: these shaders can be read.
        const unsigned why=c.kind==PrefixBuffer ? 1:c.kind==PrefixPages ? 2:
            c.kind==TargetPages || c.kind==RemappedTarget || (c.place==SecondView && c.kind<TargetPages) ? 4:0;
        assert(queueRecord[5]==why);
        assert(!!(queueRecord[1]&0x2000)==(c.kind==Unmapped) && !!(queueRecord[4]&8)==(c.kind==Unmapped));
        if (c.kind==Managed) assert(queueRecord[4]&4);
        if ((c.kind==Mirror && c.place!=SecondView) || c.kind==MirrorIndex || c.kind==ReadOnly) assert(queueRecord[4]&1);
    }
}
static uint64_t commitTime;
// The rc1 field shape on the Surface: a replayed prefix, then a pass that
// first covers the display with an image and later draws geometry from the one
// buffer all passes share. Only what the prefix's shaders may do to that
// buffer changes. A pass which stays with XCM must not have read any pixel.
enum Reuse {ReadGeometry,ReadConstants,UnusedSlot,ReadThenOther,
            // Accepted by the declarations. Refused for its own last draw.
            RefusedDraw,
            // The prefix may change what the last pass reads.
            WrittenLater,DeclaredOnly,SwitchedPipeline,CastAway,VertexWrite,Unreadable};
static std::vector<unsigned> reused(id<MTLDevice> d,Reuse kind,unsigned prefix) {
    const unsigned w=2880,h=1920;
    NSError *error=nil;
    auto lib=[d newLibraryWithSource:@"#include <metal_stdlib>\nusing namespace metal;\n"
        "struct Out {float4 p [[position]];float2 t;};\n"
        "vertex float4 at(uint i [[vertex_id]],device const float4 *v [[buffer(3)]]) {return float4(v[i].xy,0,1);}\n"
        "vertex float4 moving(uint i [[vertex_id]],device float4 *v [[buffer(3)]]) {float4 p=float4(v[i].xy,0,1);v[8+i].x=v[12+i].x;return p;}\n"
        "vertex Out placed(uint i [[vertex_id]],device const float4 *v [[buffer(3)]]) {return {float4(v[i].xy,0,1),v[i].zw};}\n"
        "fragment float4 curved(constant float4 &c [[buffer(2)]]) {return sin(c);}\n"
        "constant int where [[function_constant(0)]];\n"
        "fragment float4 anywhere(constant float4 &c [[buffer(2)]],device float4 *v [[buffer(where)]]) {for (int i=8;i<12;i++) v[i].x=v[i+4].x;return sin(c);}\n"
        "fragment float4 declared(constant float4 &c [[buffer(2)]],device float4 *v [[buffer(4)]]) {return sin(c+v[0].w*0);}\n"
        "fragment float4 written(constant float4 &c [[buffer(2)]],device float4 *v [[buffer(4)]]) {for (int i=8;i<12;i++) v[i].x=v[i+4].x;return sin(c);}\n"
        "fragment float4 hidden(constant float4 &c [[buffer(2)]],device const float4 *v [[buffer(4)]]) {\n"
        " auto q=const_cast<device float4 *>(v);for (int i=8;i<12;i++) q[i].x=v[i+4].x;return sin(c);}\n"
        "fragment float4 window(Out in [[stage_in]],texture2d<float> t [[texture(0)]],sampler s [[sampler(0)]]) {return t.sample(s,in.t);}\n"
        options:nil error:&error];
    if (!lib) NSLog(@"%@",error);
    assert(lib);
    auto make=[&](NSString *v,NSString *f) {return pipeline(d,lib,v,f,nil,false);};
    auto reading=make(@"at",@"curved"),window=make(@"placed",@"window");
    // The slot is a function constant, which SurfaceAccess.h does not follow.
    auto *specialized=[MTLRenderPipelineDescriptor new];
    auto *values=[MTLFunctionConstantValues new];
    const int slot=4;[values setConstantValue:&slot type:MTLDataTypeInt atIndex:0];
    specialized.vertexFunction=[lib newFunctionWithName:@"at"];
    specialized.fragmentFunction=[lib newFunctionWithName:@"anywhere" constantValues:values error:&error];
    specialized.colorAttachments[0].pixelFormat=MTLPixelFormatBGRA8Unorm;
    auto unreadable=[d newRenderPipelineStateWithDescriptor:specialized error:&error];assert(unreadable);
    auto dst=sharedTexture(d,w,h),src=sharedTexture(d,w,h);
    std::vector<unsigned> px(w*h,0x38383838);
    [dst replaceRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0 withBytes:px.data() bytesPerRow:w*4];
    for (unsigned i=0;i<w*h;i++) px[i]=0xff000000u|(i*0x010305u);
    [src replaceRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0 withBytes:px.data() bytesPerRow:w*4];
    // The display, the prefix's strip, the window, and where a write moves it.
    float v[16][4]={{-1,-1,0,1},{1,-1,1,1},{-1,1,0,0},{1,1,1,0},
        {-1,-1,0,0},{-.5,-1,0,0},{-1,1,0,0},{-.5,1,0,0},
        {-.25,-.5,0,.5},{.25,-.5,.25,.5},{-.25,.5,0,0},{.25,.5,.25,0}, // a texel per pixel
        {.25},{.75},{.25},{.75}};
    auto mode=d==agx ? MTLResourceStorageModeShared:MTLResourceStorageModeManaged;
    auto all=[d newBufferWithLength:16384 options:mode];
    memcpy(all.contents,v,sizeof v);
    float c[]={.4f,.9f,1.2f,1.5707963f};
    memcpy((char *)all.contents+1024,c,sizeof c);
    if (d!=agx) [all didModifyRange:NSMakeRange(0,2048)];
    auto other=[d newBufferWithBytes:v length:sizeof v options:MTLResourceStorageModeShared];
    auto queue=[d newCommandQueue];
    auto cb=[queue commandBuffer];
    auto *p=[MTLRenderPassDescriptor new];
    auto *a=p.colorAttachments[0];
    a.texture=dst;a.loadAction=MTLLoadActionLoad;a.storeAction=MTLStoreActionStore;
    auto strip=[](id<MTLRenderCommandEncoder> e) {
        [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    };
    for (unsigned i=0;i<prefix;i++) {
        auto e=[cb renderCommandEncoderWithDescriptor:p];
        [e setScissorRect:MTLScissorRect{i*64,0,64,h}];
        const bool plain=i+1!=prefix;
        if (!plain && kind==UnusedSlot) [e setFragmentBuffer:all offset:0 atIndex:4];
        [e setRenderPipelineState:reading];
        [e setVertexBuffer:all offset:64 atIndex:3];
        [e setFragmentBuffer:all offset:1024 atIndex:2];
        if (kind==ReadGeometry) [e setFragmentBytes:c length:sizeof c atIndex:2];
        if (kind==ReadConstants) [e setVertexBuffer:other offset:64 atIndex:3];
        if (!plain && kind==ReadThenOther) {
            // Only an unrelated buffer is bound where the shader writes.
            [e setRenderPipelineState:make(@"at",@"written")];
            [e setFragmentBuffer:other offset:0 atIndex:4];
        } else if (!plain && kind==VertexWrite) {
            [e setVertexBuffer:all offset:0 atIndex:3];
            [e setRenderPipelineState:make(@"moving",@"curved")];
        } else if (!plain && kind>RefusedDraw) {
            [e setFragmentBuffer:all offset:0 atIndex:4];
            // Bound while the current shader only reads.
            if (kind==SwitchedPipeline) strip(e);
            [e setRenderPipelineState:kind==Unreadable ? unreadable:make(@"at",kind==DeclaredOnly ? @"declared":kind==CastAway ? @"hidden":@"written")];
        }
        strip(e);
        [e endEncoding];
    }
    auto e=[cb renderCommandEncoderWithDescriptor:p];
    [e setRenderPipelineState:window];
    [e setVertexBytes:v length:64 atIndex:3];
    [e setFragmentTexture:src atIndex:0];
    [e setFragmentSamplerState:[d newSamplerStateWithDescriptor:[MTLSamplerDescriptor new]] atIndex:0];
    strip(e);
    [e setVertexBuffer:all offset:128 atIndex:3];
    strip(e);
    if (kind==RefusedDraw) {
        [e setRenderPipelineState:reading];[e setFragmentBytes:c length:sizeof c atIndex:2];
        [e setVertexBytes:v[4] length:64 atIndex:3];strip(e);
    }
    [e endEncoding];
    const auto before=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    [cb commit];
    commitTime=(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)-before)/1000;
    [cb waitUntilCompleted];
    assert(cb.status==MTLCommandBufferStatusCompleted);
    usleep(30000);
    [dst getBytes:px.data() bytesPerRow:w*4 fromRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0];
    return px;
}
static void reuseCases(id<MTLDevice> overlay,bool report) {
    static const char *names[]={"geometry","constants","unused","elsewhere","refused","written","declared","switched","cast","vertex","unreadable"};
    unsigned bad=0;
    for (int k=ReadGeometry;k<=Unreadable;k++) @autoreleasepool {
        const auto kind=Reuse(k);
        const auto a=reused(agx,kind,3);
        calls=0;memset(costs,0,sizeof costs);
        for (auto &v:routeAudit) v.store(0);
        const auto b=reused(overlay,kind,3);
        for (int i=0;i<200 && routeAudit[1]+routeAudit[2]<routeAudit[0];i++) usleep(1000);
        size_t wrong=0;
        for (size_t i=0;i<a.size();i++) for (unsigned s=0;s<32;s+=8)
            wrong+=abs(int((a[i]>>s)&255)-int((b[i]>>s)&255))>1;
        const unsigned gpu=kind<RefusedDraw ? 2:0,cpu=(kind==RefusedDraw ? 3:2)+3+(kind==SwitchedPipeline)-gpu;
        const unsigned reads=routeAudit[6];
        const bool ok=!wrong && routeAudit[0]==gpu && routeAudit[1]==gpu && !routeAudit[2] && routeAudit[4]==cpu &&
            (gpu || (!reads && !calls && !costs[18])) &&
            costs[14]>>12==(kind==Unreadable ? 9u:unsigned(kind>RefusedDraw));
        fprintf(stderr,"REUSE %-10s gpu=%u done=%u cpu=%u jobs=%d reads=%u KiB=%u read=%uus commit=%lluus denied=%04x inputs=%x why=%x wrong=%zu%s\n",
                names[k],routeAudit[0].load(),routeAudit[1].load(),routeAudit[4].load(),calls,reads,costs[18],costs[7],commitTime,
                costs[15],costs[17]>>12,costs[14]>>12,wrong,ok ? "":" UNEXPECTED");
        bad+=!ok;
    }
    assert(report || !bad);
}
// Whole displays that stay in place: the background, the image on it and the
// result. Every case is compared with the Mac's own Metal, and with a kernel
// that refuses, fails, gives way, or finds an image changed below the pass.
struct Kept {
    const char *name;
    unsigned prefix,passes,draws;          // replayed passes, GPU passes, draws of each
    bool cleared,part,chain;               // CHAIN samples the target of the pass before
    unsigned width;                        // of the image
    int fault,yield,fail;
    unsigned gpu;                          // draws the GPU must publish
    int asked,stores;                      // placed requests, and those into the target
    unsigned read;                         // KiB through the CPU at most
    unsigned images=1;                     // different ones, for the draws in turn
    bool half=false,program=false;         // their format, and a shader for Program.metal
    bool inner=false;                      // 34 draws leave a border and start on odd pixels
};
static std::vector<unsigned> kept(id<MTLDevice> d,const Kept &c) {
    const unsigned w=2880,h=1920;
    NSError *error=nil;
    auto lib=[d newLibraryWithSource:@"#include <metal_stdlib>\nusing namespace metal;\n"
        "struct Out {float4 p [[position]];float2 t;};\n"
        "vertex float4 at(uint i [[vertex_id]],constant float4 *v [[buffer(3)]]) {return float4(v[i].xy,0,1);}\n"
        "vertex Out placed(uint i [[vertex_id]],constant float4 *v [[buffer(3)]]) {return {float4(v[i].xy,0,1),v[i].zw};}\n"
        "fragment float4 curved(constant float4 &c [[buffer(2)]]) {return sin(c);}\n"
        "fragment float4 window(Out in [[stage_in]],texture2d<float> t [[texture(0)]],sampler s [[sampler(0)]]) {return t.sample(s,in.t);}\n"
        "fragment float4 graded(Out in [[stage_in]],texture2d<float> t [[texture(0)]],sampler s [[sampler(0)]]) {\n"
        " float4 c=t.sample(s,in.t);return float4(mix(c.rgb,float3(dot(c.rgb,float3(.3,.5,.2))),.35),c.a);}\n"
        options:nil error:&error];
    assert(lib);
    auto reading=pipeline(d,lib,@"at",@"curved",nil,false),window=pipeline(d,lib,@"placed",c.program ? @"graded":@"window",nil,true);
    auto dst=sharedTexture(d,w,h),next=sharedTexture(d,w,h),apart=sharedTexture(d,w,h);
    std::vector<unsigned> px(w*h);
    for (unsigned i=0;i<w*h;i++) px[i]=0xff000000u|(i*0x030501u);
    for (auto t:{dst,next,apart}) [t replaceRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0 withBytes:px.data() bytesPerRow:w*4];
    std::vector<id<MTLTexture>> src;
    std::vector<_Float16> fp(c.half ? 4*c.width*h:0);
    for (unsigned n=0;n<c.images;n++) {
        for (unsigned y=0;y<h;y++) for (unsigned x=0;x<c.width;x++) {
            const unsigned a=(x/7+y/5+37*n)&255,k=a*((x^y)&255)/255; // premultiplied
            const auto i=y*c.width+x;
            px[i]=a<<24|k<<16|(a/2)<<8|(a-k);
            if (c.half) for (unsigned s=0;s<4;s++) fp[4*i+s]=((px[i]>>(s==3 ? 24:16-8*s))&255)/255.f;
        }
        src.push_back(sharedTexture(d,c.width,h,c.half));
        [src[n] replaceRegion:MTLRegionMake2D(0,0,c.width,h) mipmapLevel:0 withBytes:c.half ? (void *)fp.data():px.data()
                  bytesPerRow:c.width*(c.half ? 8:4)];
    }
    if (d!=agx) meddled=c.fault==4 ? src[0].iosurface:nullptr;
    const float bars[]={-1,-1,0,0, 1,-1,0,0, -1,1,0,0, 1,1,0,0},tint[]={.4f,.9f,1.2f,1.5707963f};
    auto queue=[d newCommandQueue];
    auto cb=[queue commandBuffer];
    auto *p=[MTLRenderPassDescriptor new];
    auto *a=p.colorAttachments[0];
    a.storeAction=MTLStoreActionStore;a.loadAction=MTLLoadActionLoad;
    for (unsigned i=0;i<c.prefix;i++) {
        a.texture=c.chain ? apart:dst;
        auto e=[cb renderCommandEncoderWithDescriptor:p];
        [e setScissorRect:MTLScissorRect{i*64,0,64,h}];
        [e setRenderPipelineState:reading];
        [e setVertexBytes:bars length:sizeof bars atIndex:3];[e setFragmentBytes:tint length:sizeof tint atIndex:2];
        [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
        [e endEncoding];
    }
    auto sampler=[d newSamplerStateWithDescriptor:[MTLSamplerDescriptor new]];
    // A replayed pass writes DST. Without a chain, all others use NEXT then.
    auto target=c.prefix ? next:dst;
    for (unsigned k=0;k<c.passes;k++) {
        const bool other=c.chain && k==1;
        a.texture=other ? (target==dst ? next:dst):target;
        a.loadAction=c.cleared && !k ? MTLLoadActionClear:MTLLoadActionLoad;
        a.clearColor=MTLClearColorMake(.25,.5,.75,1);
        if (c.part) {p.renderTargetWidth=2001;p.renderTargetHeight=1111;}
        auto e=[cb renderCommandEncoderWithDescriptor:p];
        [e setRenderPipelineState:window];
        [e setFragmentSamplerState:sampler atIndex:0];
        for (unsigned i=0;i<c.draws;i++) {
            // The first one covers everything, later ones are windows on it.
            float s=i ? .25f:1,x=i ? -1+.04f*((7*i+3*k)%44):-1,y=i ? -1+.05f*((5*i+k)%36):-1;
            const float u=1.f*w/c.width;
            if (c.inner && i<34) {s=.625f/(1+i/2);x=(i&1 ? 902.f:333.f)/1440-1;y=1-(i&1 ? 1610.f:1507.f)/960;}
            const float v[]={x,y,0,1, x+2*s,y,s*(other ? 1:u),1, x,y+2*s,0,1-s, x+2*s,y+2*s,s*(other ? 1:u),1-s};
            [e setFragmentTexture:other ? target:src[i%c.images] atIndex:0];
            [e setVertexBytes:v length:sizeof v atIndex:3];
            [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
        }
        [e endEncoding];
    }
    const auto before=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    [cb commit];
    commitTime=(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)-before)/1000;
    [cb waitUntilCompleted];
    assert(cb.status==MTLCommandBufferStatusCompleted);
    usleep(30000);
    meddled=nullptr;
    std::vector<unsigned> out(2*w*h);
    [dst getBytes:out.data() bytesPerRow:w*4 fromRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0];
    [next getBytes:out.data()+w*h bytesPerRow:w*4 fromRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0];
    return out;
}
static void keptCases(id<MTLDevice> overlay,bool report) {
    // The last case switches the route off, for good.
    const Kept all[]={
        {"load",     0,1,3, 0,0,0, 2880, 0,0,0, 3, 1,1, 0},
        {"clear",    0,1,3, 1,0,0, 2880, 0,0,0, 3, 1,1, 0},
        {"area",     0,1,3, 1,1,0, 2880, 0,0,0, 3, 0,0, 60000},
        {"many",     0,1,40,0,0,0, 2880, 0,0,0, 40,2,1, 0},
        {"again",    0,3,4, 0,0,0, 2880, 0,0,0, 12,3,3, 0},
        {"sampled",  0,2,1, 0,0,1, 2880, 0,0,0, 2, 2,2, 0},
        {"padded",   0,1,3, 0,0,0, 1999, 0,0,0, 3, 1,1, 15100},
        {"ordered",  3,1,3, 0,0,0, 2880, 0,0,0, 3, 1,0, 0},
        {"history",  3,3,3, 0,0,0, 2880, 0,0,0, 9, 3,0, 0},
        {"handed on",3,2,1, 0,0,1, 2880, 0,0,0, 2, 2,0, 0},
        {"yield",    0,1,5, 0,0,0, 2880, 0,2,0, 5, 3,1, 0},
        {"not wired",0,1,3, 0,0,0, 2880, 2,0,0, 3, 0,0, 60000},
        {"gpu lost", 0,1,3, 0,0,0, 2880, 3,0,0, 0, 1,0, 0},
        {"lost late",0,1,40,0,0,0, 2880, 0,0,36,0, 2,0, 0},
        {"meddled",  3,1,3, 0,0,0, 2880, 4,0,0, 0, 1,0, 0},
        {"half",     0,1,3, 0,0,0, 1440, 0,0,0, 3, 1,1, 0, 1,true},
        {"program",  0,1,3, 0,0,0, 2880, 0,0,0, 3, 1,1, 0, 1,false,true},
        {"both",     3,1,3, 0,0,0, 1440, 0,0,0, 3, 1,0, 0, 1,true,true},
        // Four more than a request can have, and more than the arena can.
        {"crowd",    0,1,12,0,0,0, 2880, 0,0,0, 12,1,1, 86500, 12},
        {"cpu crowd",0,1,12,0,0,0, 2880, 2,0,0, 12,0,0, 400000,12},
        {"inner",    0,1,2, 0,0,0, 2880, 0,0,0, 2, 1,1, 0, 1,false,false,true},
        {"inner two",0,1,2, 0,0,0, 2880, 0,1,0, 2, 2,1, 0, 1,false,true,true},
        {"inner old",3,3,2, 0,0,0, 2880, 0,1,0, 6, 6,0, 0, 1,false,false,true},
        {"inner new",0,2,2, 1,0,0, 2880, 0,0,0, 4, 2,2, 0, 1,false,false,true},
        {"grows",    0,1,40,0,0,0, 2880, 0,0,0, 40,2,1, 0, 1,false,false,true},
        {"denied",   0,1,3, 0,0,0, 2880, 1,0,0, 3, 0,0, 60000},
        {"stays off",0,1,3, 0,0,0, 2880, 0,0,0, 3, 0,0, 60000}};
    unsigned bad=0;
    for (auto &c:all) @autoreleasepool {
        const auto a=kept(agx,c);
        calls=programs=requests=placedRequests=placedImages=placedStores=0;placedBytes=sentBytes=destinationBytes=0;
        memset(costs,0,sizeof costs);
        for (auto &v:routeAudit) v.store(0);
        placeFault=c.fault;yieldAfter=c.yield;failAt=c.fail;
        const auto b=kept(overlay,c);
        placeFault=yieldAfter=failAt=0;
        for (int i=0;i<200 && routeAudit[1]+routeAudit[2]<routeAudit[0];i++) usleep(1000);
        size_t wrong=0,peak=0;
        for (size_t i=0;i<a.size();i++) for (unsigned s=0;s<32;s+=8) {
            // Metal may clear up to the end of a tile beyond the render area.
            if (c.part && (i%2880>=2001 || i/2880%1920>=1111)) continue;
            const size_t e=abs(int((a[i]>>s)&255)-int((b[i]>>s)&255));
            peak=std::max(peak,e);wrong+=e>c.draws/8+c.passes;
        }
        const size_t cpu=(sentBytes+destinationBytes)/1024;
        const bool ok=!wrong && routeAudit[0]==c.gpu && routeAudit[1]==c.gpu && !routeAudit[2] &&
            placedRequests==c.asked && placedStores==c.stores && costs[18]<=c.read && (c.read || cpu<=16*size_t(c.asked));
        fprintf(stderr,"KEPT %-10s gpu=%u done=%u cpu=%u jobs=%d placed=%d images=%d stores=%d keptKiB=%zu crossedKiB=%zu readKiB=%u read=%uus commit=%lluus first=%04x denied=%04x wrong=%zu peak=%zu%s\n",
                c.name,routeAudit[0].load(),routeAudit[1].load(),routeAudit[4].load(),calls,placedRequests,placedImages,placedStores,
                placedBytes/1024,cpu,costs[18],costs[7],commitTime,costs[16],costs[15],wrong,peak,ok ? "":" UNEXPECTED");
        bad+=!ok;
    }
    assert(report || !bad);
}
// Several passes of one command into the same image. Only the last of the
// stores that cover each other has to be encoded, unless anything else of the
// command reads or writes in between. Sequences are data, so that random ones
// can be drawn by the Mac's own Metal as well.
struct Turn {
    enum Kind {Fill,Part,Copy,Legacy,LegacyCopy,Blit,Upload,Blend} kind;
    unsigned to,from;                      // 0 and 1 surfaces, 2 and 3 private, 4 a view of 2
    bool clear=false;
};
static std::vector<unsigned> turned(id<MTLDevice> d,const std::vector<Turn> &all) {
    constexpr unsigned w=128,h=120,images=5;
    NSError *error=nil;
    auto lib=[d newLibraryWithSource:@"#include <metal_stdlib>\nusing namespace metal;\n"
        "vertex float4 at(uint i [[vertex_id]],constant float2 *v [[buffer(3)]]) {return float4(v[i],0,1);}\n"
        "fragment float4 flat(constant float4 &c [[buffer(2)]]) {return c*float4(0.5,1,0.25,1)+float4(0,0.125,0,0);}\n"
        "fragment float4 curved(constant float4 &c [[buffer(2)]]) {return sin(c);}\n"
        "fragment float4 copied(float4 p [[position]],texture2d<float,access::read> t [[texture(0)]]) {return t.read(uint2(p.xy));}\n"
        "fragment float4 bent(float4 p [[position]],constant float4 &c [[buffer(2)]],texture2d<float,access::read> t [[texture(0)]]) {return t.read(uint2(p.xy))*sin(c.x);}\n"
        options:nil error:&error];
    if (!lib) NSLog(@"%@",error);
    assert(lib);
    auto flat=pipeline(d,lib,@"at",@"flat",nil,false),curved=pipeline(d,lib,@"at",@"curved",nil,false),
         mixed=pipeline(d,lib,@"at",@"flat",nil,true),copied=pipeline(d,lib,@"at",@"copied",nil,false),bent=pipeline(d,lib,@"at",@"bent",nil,false);
    std::vector<id<MTLTexture>> t;
    for (unsigned i=0;i<4;i++) {
        if (i<2) {t.push_back(sharedTexture(d,w,h));continue;}
        auto *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:w height:h mipmapped:NO];
        td.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget;
        td.storageMode=MTLStorageModePrivate;
        t.push_back([d newTextureWithDescriptor:td]);
    }
    t.push_back([t[2] newTextureViewWithPixelFormat:MTLPixelFormatBGRA8Unorm]);
    for (auto x:t) assert(x);
    auto queue=[d newCommandQueue];
    auto bytes=[&](unsigned seed) {
        auto b=[d newBufferWithLength:512*h options:MTLResourceStorageModeShared];
        for (unsigned k=0;k<w*h;k++) ((uint32_t *)b.contents)[k]=0xff000000u|(k*0x010305u+seed*0x2f1b11u);
        return b;
    };
    auto fill=[&](id<MTLBlitCommandEncoder> e,id<MTLTexture> to,unsigned seed) {
        [e copyFromBuffer:bytes(seed) sourceOffset:0 sourceBytesPerRow:512 sourceBytesPerImage:512*h
            sourceSize:MTLSizeMake(w,h,1) toTexture:to destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0,0,0)];
    };
    {
        auto pre=[queue commandBuffer];auto e=[pre blitCommandEncoder];
        for (unsigned i=0;i<4;i++) fill(e,t[i],i+1);
        [e endEncoding];[pre commit];[pre waitUntilCompleted];
        assert(pre.status==MTLCommandBufferStatusCompleted);
        usleep(d==agx ? 1000:20000);
    }
    auto cb=[queue commandBuffer];
    for (unsigned i=0;i<all.size();i++) {
        auto &s=all[i];
        if (s.kind==Turn::Blit) {
            auto e=[cb blitCommandEncoder];
            [e copyFromTexture:t[s.from] sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0) sourceSize:MTLSizeMake(w,h,1)
                toTexture:t[s.to] destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0,0,0)];
            [e endEncoding];continue;
        }
        if (s.kind==Turn::Upload) {auto e=[cb blitCommandEncoder];fill(e,t[s.to],40+i);[e endEncoding];continue;}
        auto *p=[MTLRenderPassDescriptor new];
        auto *a=p.colorAttachments[0];
        a.texture=t[s.to];a.storeAction=MTLStoreActionStore;
        a.loadAction=s.clear ? MTLLoadActionClear:MTLLoadActionLoad;
        a.clearColor=MTLClearColorMake((i%5)*.25,(i%3)*.5,(i%2),1);
        auto e=[cb renderCommandEncoderWithDescriptor:p];
        [e setRenderPipelineState:s.kind==Turn::Copy ? copied:s.kind==Turn::Legacy ? curved:s.kind==Turn::LegacyCopy ? bent:s.kind==Turn::Blend ? mixed:flat];
        const float c[]={((i*37+5)%64)/64.f,((i*23+9)%32)/64.f,((i*11+3)%64)/64.f,s.kind==Turn::Blend ? .5f:1};
        const float x=-.9f+.1f*((i*7)%9),y=-.8f+.1f*((i*5)%7);
        const bool full=s.kind==Turn::Fill || s.kind==Turn::Copy || s.kind==Turn::Blend;
        const float v[]={full ? -1:x,full ? -1:y,full ? 1:x+.8f,full ? -1:y,full ? -1:x,full ? 1:y+.7f,full ? 1:x+.8f,full ? 1:y+.7f};
        [e setVertexBytes:v length:sizeof v atIndex:3];
        [e setFragmentBytes:c length:sizeof c atIndex:2];
        if (s.kind==Turn::Copy || s.kind==Turn::LegacyCopy) [e setFragmentTexture:t[s.from] atIndex:0];
        if (s.kind==Turn::Copy) [e setScissorRect:MTLScissorRect{(i*13)%40,(i*7)%30,60,50}];
        [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
        [e endEncoding];
    }
    [cb commit];[cb waitUntilCompleted];
    assert(cb.status==MTLCommandBufferStatusCompleted);
    auto out=[d newBufferWithLength:4*512*h options:MTLResourceStorageModeShared];
    auto final=[queue commandBuffer];auto read=[final blitCommandEncoder];
    for (unsigned i=0;i<4;i++) [read copyFromTexture:t[i] sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
        sourceSize:MTLSizeMake(w,h,1) toBuffer:out destinationOffset:i*512*h destinationBytesPerRow:512 destinationBytesPerImage:512*h];
    [read endEncoding];[final commit];[final waitUntilCompleted];
    assert(final.status==MTLCommandBufferStatusCompleted);
    usleep(d==agx ? 0:2000);
    std::vector<unsigned> px(4*w*h);
    memcpy(px.data(),out.contents,px.size()*4);
    return px;
}
static void storeCases(id<MTLDevice> overlay,bool report) {
    using T=Turn;
    // A replayed pass first, as in every command of the rc1 field log.
    const T lost{T::Legacy,3,0};
    struct Case {const char *name;std::vector<T> turns;unsigned failing,stores,cpu;};
    std::vector<Case> all={
        {"covered",    {lost,{T::Fill,0},{T::Part,0},{T::Fill,0},{T::Fill,0}},0,1,1},
        {"private",    {lost,{T::Fill,2},{T::Fill,2},{T::Fill,2}},0,1,1},
        {"smaller",    {lost,{T::Fill,0},{T::Part,0}},0,2,1},
        {"cleared",    {lost,{T::Part,2},{T::Part,2,0,true}},0,1,1},
        {"apart",      {lost,{T::Fill,0},{T::Fill,1},{T::Fill,2},{T::Fill,0},{T::Fill,1}},0,3,1},
        {"sampled",    {lost,{T::Fill,2},{T::Copy,1,2},{T::Fill,2}},0,2,1},
        {"replay",     {lost,{T::Fill,0},{T::Fill,0},{T::Legacy,0},{T::Fill,1}},0,2,2},
        {"replay reads",{lost,{T::Fill,2},{T::LegacyCopy,1,2},{T::Fill,2}},0,2,2},
        {"blit reads", {lost,{T::Fill,2},{T::Blit,0,2}},0,0,2},
        {"upload",     {{T::Fill,2},{T::Upload,3},{T::Copy,2,3},{T::Fill,2}},0,2,0},
        {"view",       {lost,{T::Fill,2},{T::Fill,4},{T::Fill,2}},0,3,1},
        // The covering store fails: what it covered comes first, then XCM.
        {"fails",      {lost,{T::Fill,0},{T::Part,0},{T::Fill,0}},1,3,2},
        {"fails twice",{lost,{T::Part,2},{T::Copy,0,2},{T::Part,2,0,true},{T::Fill,1}},2,4,2},
        {"fails on top",{lost,{T::Fill,2},{T::Part,2},{T::Blend,2}},1,3,2},
        // It reads an image whose own store a later pass covers.
        {"fails reading",{lost,{T::Fill,3},{T::Part,3},{T::Copy,1,3},{T::Blend,3}},1,4,2},
        {"first fails",{lost,{T::Part,0},{T::Part,1}},1,2,2}};
    unsigned bad=0;
    size_t before=0;
    const auto compare=[&](const char *name,const std::vector<T> &turns,unsigned failing,int stores,int cpu) {
        const auto a=turned(agx,turns);
        calls=0;for (auto &v:routeAudit) v.store(0);
        encodedStores=0;encodedBytes=0;storeFault=0;
        for (auto &v:stats) v.store(0);
        storeFault=failing;
        const auto b=turned(overlay,turns);
        storeFault=0;
        for (int i=0;i<200 && routeAudit[1]+routeAudit[2]<routeAudit[0];i++) usleep(1000);
        unsigned wrong=0,peak=0;
        for (size_t i=0;i<a.size();i++) for (unsigned s=0;s<32;s+=8) {
            unsigned e=abs(int((a[i]>>s)&255)-int((b[i]>>s)&255));
            peak=std::max(peak,e);wrong+=e>1;
        }
        const bool ok=!wrong && routeAudit[0]==routeAudit[1] && !routeAudit[2] &&
            (stores<=0 || int(encodedStores)==stores) && (cpu<0 || int(routeAudit[4])==cpu);
        before+=encodedStores;
        if (stores>=0 || !ok) fprintf(stderr,"STORE %-12s encoded=%u KiB=%zu left out=%u gpu=%u done=%u cpu=%u wrong=%u peak=%u%s\n",name,
                encodedStores.load(),encodedBytes/1024,stats[27].load(),routeAudit[0].load(),routeAudit[1].load(),routeAudit[4].load(),
                wrong,peak,ok ? "":" UNEXPECTED");
        if (!ok && stores<0) for (auto &t:turns) fprintf(stderr,"  %d to %u from %u%s\n",t.kind,t.to,t.from,t.clear ? " clear":"");
        bad+=!ok;
    };
    for (auto &c:all) @autoreleasepool {compare(c.name,c.turns,c.failing,c.stores,c.cpu);}
    // Random orders, half of them with failed stores.
    before=0;
    const unsigned known=bad;
    // SURFACE_STORES=SEED draws more of them.
    const char *seed=getenv("SURFACE_STORES");
    unsigned x=seed ? atoi(seed):20261227;
    const unsigned orders=seed ? 1200:240;
    const auto next=[&](unsigned n) {x^=x<<13;x^=x>>17;x^=x<<5;return x%n;};
    for (unsigned i=0;i<orders;i++) @autoreleasepool {
        std::vector<T> turns;
        if (i&2) turns.push_back(lost);
        const unsigned images=1+next(5);
        for (unsigned n=3+next(8);n--;) {
            static const T::Kind kinds[]={T::Fill,T::Fill,T::Fill,T::Fill,T::Part,T::Part,T::Copy,T::Copy,T::Legacy,T::LegacyCopy,T::Blit,T::Upload,T::Blend,T::Blend};
            T t{kinds[next(14)],next(images),next(5),!next(4)};
            const auto root=[](unsigned v) {return v==4 ? 2u:v;};
            while (root(t.from)==root(t.to)) t.from=next(5);
            turns.push_back(t);
        }
        char name[32];snprintf(name,sizeof name,"random %u",i);
        compare(name,turns,i&1 ? 1+next(15):0,-1,-1);
    }
    fprintf(stderr,"STORE %u random orders encoded=%zu bad=%u\n",orders,before,bad-known);
    assert(report || !bad);
}
// Fragment shaders no fixed Layer.metal case covers, all written for this
// test. The plug-in evaluates their uniform control flow and sends the rest
// as operations for Program.metal, or leaves the pass to XCM.
enum Trace {Uniform,Memo,Convert,Wraps,Mask,Images,Wide,Garbage,Fetch,Signed,Tall,Ordered,FailFirst,FailLater,
            // Must stay with XCM.
            Used,Discard,Sine,Modulo};
static unsigned drawsOf(Trace k) {return k==Uniform ? 5:k==Memo ? 32:k==Wraps ? 4:k==Mask ? 3:1;}
static std::vector<int> traced(id<MTLDevice> d,Trace kind) {
    const unsigned w=kind==Tall || kind==FailLater ? 1200:128,h=kind==Tall || kind==FailLater ? 900:128;
    const bool wide=kind==Wide;
    NSError *error=nil;
    auto lib=[d newLibraryWithSource:@"#include <metal_stdlib>\nusing namespace metal;\n"
        "struct Vin {float2 p [[attribute(0)]];float2 t [[attribute(1)]];half4 c [[attribute(2)]];float4 extra [[attribute(3)]];};\n"
        "struct Out {float4 p [[position]];float2 t;half4 c;float4 extra;};\n"
        "struct Set {int mode;float gain;float2 size;float4 tint;float4 m[3];};\n"
        "vertex Out place(Vin in [[stage_in]]) {return {float4(in.p,0,1),in.t,in.c,in.extra};}\n"
        "fragment half4 uniforms(Out in [[stage_in]],constant Set &s [[buffer(1)]],texture2d<half> t [[texture(0)]],sampler q [[sampler(0)]]) {\n"
        " half4 c=in.c;\n"
        " switch (s.mode) {case 0:c*=half(s.gain);break;case 1:c=t.sample(q,in.t)*c.a;break;\n"
        "  case 2:{half4 a=t.sample(q,in.t);half g=dot(a.rgb,half3(.25h,.5h,.25h));c=mix(a,half4(g,g,g,a.a),half(s.gain));break;}\n"
        "  default:for (int i=0;i<s.mode;i++) c.rgb=min(c.rgb+half3(s.tint.rgb),1.h);}\n"
        " return c;}\n"
        "static float3 toLinear(float3 v) {return select(pow((v+.055)/1.055,2.4),v/12.92,v<=.04045);}\n"
        "static float3 toGamma(float3 v) {return select(1.055*pow(v,1/2.4)-.055,v*12.92,v<=.0031308);}\n"
        "fragment float4 convert(Out in [[stage_in]],constant Set &s [[buffer(1)]],texture2d<float> t [[texture(0)]],sampler q [[sampler(0)]]) {\n"
        " float4 c=t.sample(q,in.t);if (c.a>0) c.rgb/=c.a;\n"
        " float3 v=toLinear(c.rgb);v=float3(dot(v,s.m[0].xyz),dot(v,s.m[1].xyz),dot(v,s.m[2].xyz));\n"
        " return float4(toGamma(saturate(v))*c.a,c.a);}\n"
        "fragment half4 mask(Out in [[stage_in]],constant Set &s [[buffer(1)]]) {\n"
        " float2 e=abs(in.t-.5)*s.size-s.size*.5+s.gain;float r=length(max(e,0))+min(max(e.x,e.y),0.)-s.gain;\n"
        " return half4(s.tint)*half(saturate(.5-r/fwidth(r)));}\n"
        "fragment half4 images(Out in [[stage_in]],texture2d<half> a [[texture(0)]],texture2d<half> b [[texture(3)]],\n"
        "  sampler q [[sampler(0)]],sampler z [[sampler(1)]]) {return (a.sample(q,in.t)+a.sample(z,in.t)+b.sample(q,in.t.yx)*2.h)*.25h;}\n"
        "fragment float4 fetched(Out in [[stage_in]],texture2d<float> t [[texture(0)]]) {\n"
        " constexpr sampler px(coord::pixel,filter::nearest);\n"
        " return .5*t.read(uint2(min(in.p.xy,float2(t.get_width(),t.get_height())-1.)))+.5*t.sample(px,in.p.xy*.5);}\n"
        "fragment float4 modulo(Out in [[stage_in]],texture2d<float> t [[texture(0)]]) {\n"
        " return t.read(uint2(in.p.xy)%uint2(t.get_width(),t.get_height()));}\n"
        "fragment float4 negative(Out in [[stage_in]],constant Set &s [[buffer(1)]]) {\n"
        " int n=s.mode-3;short q=short(n*70);char z=char(q);uint u=uint(n);int back=int(-s.size.x*.031);\n"
        " return float4(float(n)*-.2,float(q)*-.004,float(z)*.012+float(half(q))*-.002,float(u>>28)*.05)*in.t.x+float(back)*-.05+float(uchar(z))*.001;}\n"
        "fragment float4 heavy(Out in [[stage_in]],constant Set &s [[buffer(1)]],texture2d<float> t [[texture(0)]],sampler q [[sampler(0)]]) {\n"
        " float4 c=0;for (int i=0;i<16;i++) c+=t.sample(q,in.t+float2(i-8,(i*5)%16-8)/s.size*.2)*(1+i*s.tint.x);\n"
        " float r=length(in.t-.5)-.3;return c/22.*saturate(.5-r/fwidth(r));}\n"
        "fragment float4 extra(Out in [[stage_in]]) {return saturate(in.extra)*sqrt(in.t.x);}\n"
        "fragment half4 hole(Out in [[stage_in]]) {if (in.t.x<.5) discard_fragment();return in.c;}\n"
        "fragment float4 curved(constant float4 &c [[buffer(2)]]) {return sin(c);}\n"
        options:nil error:&error];
    if (!lib) NSLog(@"%@",error);
    assert(lib);
    struct V {float p[2],t[2];_Float16 c[4];float extra[4];};
    auto *layout=[MTLVertexDescriptor new];
    const MTLVertexFormat formats[]={MTLVertexFormatFloat2,MTLVertexFormatFloat2,MTLVertexFormatHalf4,MTLVertexFormatFloat4};
    const size_t offsets[]={0,8,16,24};
    for (unsigned i=0;i<4;i++) {
        layout.attributes[i].format=formats[i];layout.attributes[i].offset=offsets[i];layout.attributes[i].bufferIndex=0;
    }
    layout.layouts[0].stride=sizeof(V);
    const auto fmt=wide ? MTLPixelFormatRGBA16Float:MTLPixelFormatBGRA8Unorm;
    const bool over=kind==Mask || kind==Memo;
    NSString *names[]={@"uniforms",@"uniforms",@"convert",@"images",@"mask",@"images",@"convert",@"uniforms",@"fetched",@"negative",
                       @"heavy",@"uniforms",@"uniforms",@"heavy",@"extra",@"hole",@"curved",@"modulo"};
    auto ps=pipeline(d,lib,@"place",names[kind],layout,over,0,0,fmt);
    auto dst=wide ? make(d,w,h,fmt):make(d,w,h);
    const unsigned sw=61,sh=37;
    id<MTLTexture> images[2];
    for (unsigned k=0;k<2;k++) {
        const bool half=wide && !k;
        images[k]=make(d,sw,sh,half ? MTLPixelFormatRGBA16Float:MTLPixelFormatBGRA8Unorm);
        std::vector<uint32_t> px(sw*sh);
        std::vector<_Float16> fp(4*sw*sh);
        for (unsigned y=0;y<sh;y++) for (unsigned x=0;x<sw;x++) {
            const unsigned a=k ? 255:128+(x*2),r=x*4*a/255,g=y*6*a/255,b=(x+y)*2*a/255;
            px[y*sw+x]=a<<24|r<<16|g<<8|b;
            const float v[]={r/255.f,g/255.f,b/255.f,a/255.f};
            for (unsigned c=0;c<4;c++) fp[4*(y*sw+x)+c]=v[c];
        }
        [images[k] replaceRegion:MTLRegionMake2D(0,0,sw,sh) mipmapLevel:0 withBytes:half ? (void *)fp.data():px.data() bytesPerRow:sw*(half ? 8:4)];
    }
    auto sampler=[&](MTLSamplerMinMagFilter f,MTLSamplerAddressMode s,MTLSamplerAddressMode t) {
        auto *sd=[MTLSamplerDescriptor new];sd.minFilter=sd.magFilter=f;sd.sAddressMode=s;sd.tAddressMode=t;
        return [d newSamplerStateWithDescriptor:sd];
    };
    auto cb=[[d newCommandQueue] commandBuffer];
    auto *p=[MTLRenderPassDescriptor new];
    auto *a=p.colorAttachments[0];
    if (kind==Ordered) {
        // The sampled image is first drawn by a pass that stays with XCM.
        a.texture=images[0];a.loadAction=MTLLoadActionLoad;a.storeAction=MTLStoreActionStore;
        auto e=[cb renderCommandEncoderWithDescriptor:p];
        [e setRenderPipelineState:pipeline(d,lib,@"place",@"curved",layout,false)];
        const float c[]={.4f,.9f,1.2f,1.5f};
        const V q[]={{{-.5f,-.5f}},{{.5f,-.5f}},{{-.5f,.5f}},{{.5f,.5f}}};
        [e setVertexBytes:q length:sizeof q atIndex:0];[e setFragmentBytes:c length:sizeof c atIndex:2];
        [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];[e endEncoding];
    }
    a.texture=dst;a.loadAction=MTLLoadActionClear;a.storeAction=MTLStoreActionStore;a.clearColor=MTLClearColorMake(.25,.5,.75,1);
    auto e=[cb renderCommandEncoderWithDescriptor:p];
    [e setRenderPipelineState:ps];
    const unsigned draws=drawsOf(kind);
    for (unsigned i=0;i<draws;i++) {
        struct {int mode;float gain,size[2],tint[4],m[3][4];} set={int(i%5),.75f,{100,60},{.05f,.1f,.02f,.5f},
            {{1.2249f,-.2247f,0,0},{-.042f,1.0421f,0,0},{-.0197f,-.0786f,1.0979f,0}}};
        float x0=-1+.02f*i,y0=-.9f+.03f*i,x1=x0+1.3f,y1=y0+1.4f,t0=0,t1=1;
        if (kind==Memo) {
            // 20 sets of uniforms, then 12 again: more than a pipeline remembers.
            set.mode=2;set.gain=(i%20)/20.f;x0=-1+.05f*i;x1=x0+.04f;
        }
        if (kind==Wraps) {t0=-1.3f;t1=2.2f;x0=-1+.5f*i;x1=x0+.5f;}
        if (kind==Tall || kind==FailLater) {x0=y0=-1;x1=y1=1;}
        if (kind==Mask) {
            // Odd edges: the derivatives keep the target's own 2 x 2 groups.
            x0=-1+(2*(3+7*i))/float(w);y0=1-(2*(65+9*i))/float(h);x1=x0+200.f/w;y1=y0+120.f/h;set.gain=9+i;
            [e setScissorRect:MTLScissorRect{5+i,7+i,99,77}];
        }
        V q[]={{{x0,y0},{t0,t1}},{{x1,y0},{t1,t1}},{{x0,y1},{t0,t0}},{{x1,y1},{t1,t0}}};
        for (auto &v:q) {
            const float c[]={.9f,.6f,.3f,.8f};
            // Core Animation leaves fields a fragment never reads unwritten.
            const float junk[]={NAN,INFINITY,-3e33f,1e9f};
            for (unsigned k=0;k<4;k++) {v.c[k]=c[k];v.extra[k]=kind==Used ? 1e9f:junk[k];}
        }
        static_assert(sizeof(V)==40);
        const MTLSamplerAddressMode modes[]={MTLSamplerAddressModeRepeat,MTLSamplerAddressModeMirrorRepeat,
                                             MTLSamplerAddressModeClampToZero,MTLSamplerAddressModeClampToEdge};
        const auto s=kind==Wraps ? modes[i%4]:MTLSamplerAddressModeClampToEdge;
        const float c[]={.4f,.9f,1.2f,1.5f};
        [e setVertexBytes:q length:sizeof q atIndex:0];
        [e setFragmentBytes:&set length:sizeof set atIndex:1];
        // State that repeats is only set once.
        if (!i || kind==Wraps) {
        [e setFragmentBytes:c length:sizeof c atIndex:2];
        [e setFragmentTexture:images[0] atIndex:0];[e setFragmentTexture:images[1] atIndex:3];
        [e setFragmentSamplerState:sampler(MTLSamplerMinMagFilterLinear,s,kind==Wraps ? modes[(i+1)%4]:s) atIndex:0];
        [e setFragmentSamplerState:sampler(MTLSamplerMinMagFilterNearest,s,s) atIndex:1];
        }
        [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    }
    [e endEncoding];[cb commit];[cb waitUntilCompleted];assert(cb.status==MTLCommandBufferStatusCompleted);
    usleep(10000);
    std::vector<int> out(4*w*h);
    if (wide) {
        std::vector<_Float16> fp(out.size());
        [dst getBytes:fp.data() bytesPerRow:8*w fromRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0];
        for (size_t i=0;i<out.size();i++) out[i]=int(std::lround(float(fp[i])*255));
    } else {
        std::vector<uint8_t> px(out.size());
        [dst getBytes:px.data() bytesPerRow:4*w fromRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0];
        std::copy(px.begin(),px.end(),out.begin());
    }
    return out;
}
static void traceCases(id<MTLDevice> overlay) {
    static const char *names[]={"uniform","memo","convert","wraps","mask","images","wide","garbage","fetch","signed","tall","ordered",
                                "failfirst","faillater","used","discard","sine","modulo"};
    for (int k=Uniform;k<=Modulo;k++) @autoreleasepool {
        const auto kind=Trace(k);
        const auto a=traced(agx,kind);
        calls=programs=0;failAt=kind==FailFirst ? 1:kind==FailLater ? 2:0;
        firstReason=0;
        for (auto &v:routeAudit) v.store(0);
        const auto b=traced(overlay,kind);
        failAt=0;
        for (int i=0;i<200 && routeAudit[1]+routeAudit[2]<routeAudit[0];i++) usleep(1000);
        unsigned peak=0,wrong=0;
        for (size_t i=0;i<a.size();i++) {const unsigned e=abs(a[i]-b[i]);peak=std::max(peak,e);wrong+=e>1;}
        fprintf(stderr,"TRACE %-9s jobs=%d programs=%d gpu=%u done=%u cpu=%u first=%04x wrong=%u peak=%u\n",names[k],calls,programs,
                routeAudit[0].load(),routeAudit[1].load(),routeAudit[4].load(),firstReason,wrong,peak);
        assert(!wrong);
        const unsigned draws=drawsOf(kind),gpu=kind<FailFirst ? draws:0;
        assert(routeAudit[0]==gpu && routeAudit[1]==gpu && !routeAudit[2] && routeAudit[4]==draws-gpu+(kind==Ordered));
        if (gpu) assert(programs);
        if (kind==Tall) assert(programs>1);
        if (kind==FailFirst) assert(calls==1);
        if (kind==FailLater) assert(calls==2);
        if (kind>=Used) assert(!calls);
    }
}
// Everything that shares, limits or repeats work inside one encoder or one
// command. The reference is always the same pass on the Mac's own Metal.
enum Batch {Many,Yield,Broken,Apart,Damage,AreaShared,AreaPrivate,AreaOrdered,Masks,Plane,PlaneBand,Position,Own,Stored,
            Linear,LinearOrdered,LinearBound,LinearWritten};
static std::vector<unsigned> batched(id<MTLDevice> d,Batch kind) {
    const bool big=kind==Damage || kind==Apart,area=kind>=AreaShared && kind<=AreaOrdered;
    const bool plane=kind>=Plane && kind<=Stored,linear=kind>=Linear;
    const unsigned w=big ? 2880:kind==PlaneBand ? 2000:kind<=Broken ? 640:128,h=big ? 1920:kind==PlaneBand ? 1500:kind<=Broken ? 480:120;
    NSError *error=nil;
    auto lib=[d newLibraryWithSource:@"#include <metal_stdlib>\nusing namespace metal;\n"
        "struct Out {float4 p [[position]];float2 t;};\n"
        "vertex Out placed(uint i [[vertex_id]],device const float4 *v [[buffer(3)]]) {return {float4(v[i].xy,0,1),v[i].zw};}\n"
        "fragment float4 window(Out in [[stage_in]],texture2d<float> t [[texture(0)]],sampler s [[sampler(0)]]) {return t.sample(s,in.t);}\n"
        "fragment float4 flat(constant float4 &c [[buffer(2)]]) {return c*float4(0.5,1,0.25,1)+float4(0,0.125,0,0);}\n"
        "fragment float4 curved(constant float4 &c [[buffer(2)]]) {return sin(c);}\n"
        "fragment float4 holding(constant float4 &c [[buffer(2)]],device half4 *held [[buffer(9)]]) {return sin(c+held[0].x*0);}\n"
        "fragment float4 soft(Out in [[stage_in]],constant float4 &c [[buffer(2)]]) {return c*saturate(1.2-length(in.t-.5)*2);}\n"
        "struct One {float4 c [[color(1)]];};\n"
        "fragment One drawn(Out in [[stage_in]],constant float4 &c [[buffer(2)]]) {return {c*saturate(1.2-length(in.t-.5)*2)};}\n"
        "fragment float4 merged(Out in [[stage_in]],float4 b [[color(1)]],constant float4 &c [[buffer(2)]]) {return b*c.x+float4(0,in.t.x*.1,0,0);}\n"
        "fragment float4 placedMerge(Out in [[stage_in]],float4 b [[color(1)]]) {return b*.5+float4(floor(in.p.x*.125)*.01,floor(in.p.y*.125)*.01,0,.25);}\n"
        "fragment float4 inverted(float4 b [[color(0)]],constant float4 &c [[buffer(2)]]) {return float4(c.rgb-b.rgb*c.rgb,1);}\n"
        "fragment float4 toned(Out in [[stage_in]],texture2d<float> t [[texture(0)]],texture2d<float> a [[texture(1)]],texture2d<float> k [[texture(3)]],\n"
        "  sampler s [[sampler(0)]]) {float4 c=t.sample(s,in.t);c.r=k.sample(s,float2(c.r,.5)).r;c.g=k.sample(s,float2(c.g,.5)).g;return c*a.sample(s,in.t).a;}\n"
        options:nil error:&error];
    if (!lib) NSLog(@"%@",error);
    assert(lib);
    const auto planeFormat=MTLPixelFormatRGBA16Float;
    auto make=[&](NSString *fs,bool over,unsigned slot=0,MTLColorWriteMask mask=MTLColorWriteMaskAll) {
        auto *p=[MTLRenderPipelineDescriptor new];
        p.vertexFunction=[lib newFunctionWithName:@"placed"];p.fragmentFunction=[lib newFunctionWithName:fs];
        assert(p.vertexFunction && p.fragmentFunction);
        p.colorAttachments[0].pixelFormat=MTLPixelFormatBGRA8Unorm;
        if (plane) p.colorAttachments[1].pixelFormat=planeFormat;
        for (unsigned i=0;i<=unsigned(plane);i++) p.colorAttachments[i].writeMask=i==slot ? mask:MTLColorWriteMaskNone;
        auto *a=p.colorAttachments[slot];
        a.blendingEnabled=over;a.sourceRGBBlendFactor=a.sourceAlphaBlendFactor=MTLBlendFactorOne;
        a.destinationRGBBlendFactor=a.destinationAlphaBlendFactor=over ? MTLBlendFactorOneMinusSourceAlpha:MTLBlendFactorZero;
        NSError *e=nil;
        auto s=[d newRenderPipelineStateWithDescriptor:p error:&e];
        if (!s) NSLog(@"%@",e);
        assert(s);return s;
    };
    auto hidden=[&](unsigned x,unsigned y,MTLPixelFormat f,MTLStorageMode mode=MTLStorageModePrivate) {
        auto *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:f width:x height:y mipmapped:NO];
        td.usage=mode==MTLStorageModeMemoryless ? MTLTextureUsageRenderTarget:MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget;
        td.storageMode=mode;
        auto t=[d newTextureWithDescriptor:td];assert(t);return t;
    };
    auto queue=[d newCommandQueue];
    auto move=[&](id<MTLTexture> t,id<MTLBuffer> b,bool out) {
        const unsigned x=unsigned(t.width),y=unsigned(t.height);
        auto cb=[queue commandBuffer];auto e=[cb blitCommandEncoder];
        if (out) [e copyFromTexture:t sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0) sourceSize:MTLSizeMake(x,y,1)
                    toBuffer:b destinationOffset:0 destinationBytesPerRow:x*4 destinationBytesPerImage:x*y*4];
        else [e copyFromBuffer:b sourceOffset:0 sourceBytesPerRow:x*4 sourceBytesPerImage:x*y*4 sourceSize:MTLSizeMake(x,y,1)
                     toTexture:t destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0,0,0)];
        [e endEncoding];[cb commit];[cb waitUntilCompleted];assert(cb.status==MTLCommandBufferStatusCompleted);
        usleep(10000);
    };
    auto fill=[&](id<MTLTexture> t,unsigned seed) {
        const unsigned x=unsigned(t.width),y=unsigned(t.height);
        auto b=[d newBufferWithLength:x*y*4 options:MTLResourceStorageModeShared];
        for (unsigned i=0;i<x*y;i++) ((uint32_t *)b.contents)[i]=0xff000000u|((i%x)*0x010301u+(i/x)*0x020105u+seed);
        move(t,b,false);
    };
    const bool surface=kind<=AreaShared || kind==AreaOrdered || linear;
    id<MTLTexture> dst=surface ? sharedTexture(d,w,h):hidden(w,h,MTLPixelFormatBGRA8Unorm);
    fill(dst,0x203040);
    auto image=hidden(200,150,MTLPixelFormatBGRA8Unorm);fill(image,0x102030);
    auto near=[d newSamplerStateWithDescriptor:[MTLSamplerDescriptor new]];
    auto cb=[queue commandBuffer];
    auto pass=[&](id<MTLTexture> t,MTLLoadAction load) {
        auto *p=[MTLRenderPassDescriptor new];
        auto *a=p.colorAttachments[0];
        a.texture=t;a.loadAction=load;a.storeAction=MTLStoreActionStore;a.clearColor=MTLClearColorMake(.25,.5,.75,1);
        return p;
    };
    // X0 to Y1 in pixels of the target, with the image or a color.
    auto quad=[&](id<MTLRenderCommandEncoder> e,float x0,float y0,float x1,float y1,std::array<float,4> c,float tw,float th) {
        const float l=2*x0/tw-1,r=2*x1/tw-1,t=1-2*y0/th,b=1-2*y1/th;
        const float v[]={l,b,0,1,r,b,1,1,l,t,0,0,r,t,1,0};
        [e setVertexBytes:v length:sizeof v atIndex:3];
        [e setFragmentBytes:c.data() length:16 atIndex:2];
        [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    };
    auto show=[&](id<MTLRenderCommandEncoder> e,id<MTLTexture> t) {
        [e setFragmentTexture:t atIndex:0];[e setFragmentSamplerState:near atIndex:0];
    };
    auto legacy=[&](id<MTLTexture> t,id<MTLBuffer> bound,bool writes=false) {
        auto e=[cb renderCommandEncoderWithDescriptor:pass(t,MTLLoadActionLoad)];
        [e setRenderPipelineState:make(writes ? @"holding":@"curved",false)];
        if (bound) [e setFragmentBuffer:bound offset:0 atIndex:9];
        quad(e,4,4,30,20,{.4f,.9f,.2f,1.5f},t.width,t.height);[e endEncoding];
    };
    if (kind<=Broken) {
        // More operations than an encoder used to keep, one image, and draws
        // that overlap their neighbors.
        auto e=[cb renderCommandEncoderWithDescriptor:pass(dst,MTLLoadActionLoad)];
        auto textured=make(@"window",false),solid=make(@"flat",true),round=make(@"soft",true);
        for (unsigned i=0;i<100;i++) {
            const float x=20+(i%10)*50,y=15+(i/10)*40;
            [e setRenderPipelineState:i%3 ? i%3==1 ? solid:round:textured];
            show(e,image);
            quad(e,x,y,x+80,y+60,{(i%7)*.1f,(i%5)*.12f,(i%3)*.2f,.5f},w,h);
        }
        [e endEncoding];
    } else if (big) {
        auto e=[cb renderCommandEncoderWithDescriptor:pass(dst,MTLLoadActionLoad)];
        [e setRenderPipelineState:make(@"window",false)];show(e,image);
        quad(e,40,30,140,130,{},w,h);
        if (kind==Apart) quad(e,2700,1700,2850,1890,{},w,h);
        [e endEncoding];
        if (kind==Damage) {
            // This one needs all the rows the first pass never touched.
            auto small=hidden(160,96,MTLPixelFormatBGRA8Unorm);
            e=[cb renderCommandEncoderWithDescriptor:pass(small,MTLLoadActionClear)];
            [e setRenderPipelineState:make(@"window",false)];show(e,dst);
            quad(e,0,0,160,96,{},160,96);[e endEncoding];
            [cb commit];[cb waitUntilCompleted];assert(cb.status==MTLCommandBufferStatusCompleted);
            auto out=[d newBufferWithLength:160*96*4 options:MTLResourceStorageModeShared];
            move(small,out,true);
            std::vector<unsigned> px(160*96);memcpy(px.data(),out.contents,px.size()*4);return px;
        }
    } else if (area) {
        if (kind==AreaOrdered) legacy(dst,nil);
        // Apple GPUs clear whole tiles around the area, which Metal leaves
        // undefined. The reference clears exactly the area with a draw.
        auto *p=pass(dst,d==agx ? MTLLoadActionLoad:MTLLoadActionClear);
        p.renderTargetWidth=51;p.renderTargetHeight=43;
        auto e=[cb renderCommandEncoderWithDescriptor:p];
        if (d==agx) {[e setRenderPipelineState:make(@"flat",false)];quad(e,0,0,51,43,{.5f,.375f,3,1},51,43);}
        [e setRenderPipelineState:make(@"window",false)];show(e,image);
        quad(e,10,9,42,73,{},51,43);[e endEncoding];
        // A later pass keeps the pixels outside, and draws across the edge.
        e=[cb renderCommandEncoderWithDescriptor:pass(dst,MTLLoadActionLoad)];
        [e setRenderPipelineState:make(@"soft",true)];
        quad(e,30,20,110,100,{.5f,.2f,.1f,.6f},w,h);[e endEncoding];
    } else if (kind==Masks) {
        auto e=[cb renderCommandEncoderWithDescriptor:pass(dst,MTLLoadActionLoad)];
        NSString *names[]={@"flat",@"flat",@"soft",@"soft",@"flat"};
        const MTLColorWriteMask masks[]={MTLColorWriteMaskAll,MTLColorWriteMaskRed|MTLColorWriteMaskAlpha,MTLColorWriteMaskAll,
                                         MTLColorWriteMaskGreen,MTLColorWriteMaskAll};
        for (unsigned i=0;i<5;i++) {
            [e setRenderPipelineState:make(names[i],i>1,0,masks[i])];
            quad(e,10+13*i,8+11*i,70+13*i,60+11*i,{.8f-.1f*i,.2f+.1f*i,.5f,.7f},w,h);
        }
        [e endEncoding];
    } else if (plane) {
        auto *p=pass(dst,MTLLoadActionLoad);
        auto *a=p.colorAttachments[1];
        a.texture=hidden(w,h,planeFormat,kind==Stored ? MTLStorageModePrivate:MTLStorageModeMemoryless);
        a.loadAction=kind==Position ? MTLLoadActionDontCare:MTLLoadActionClear;a.clearColor=MTLClearColorMake(.1,.2,.05,.25);
        a.storeAction=kind==Stored ? MTLStoreActionStore:MTLStoreActionDontCare;
        auto e=[cb renderCommandEncoderWithDescriptor:p];
        auto draw=make(@"drawn",true,1),cover=make(@"drawn",false,1);
        auto merge=make(kind==Position ? @"placedMerge":@"merged",true);
        const float k=kind==PlaneBand ? 12:1;
        if (kind==Own) {
            [e setRenderPipelineState:make(@"flat",true)];quad(e,5,5,90,80,{.6f,.3f,.8f,.5f},w,h);
            [e setRenderPipelineState:make(@"inverted",false)];
            [e setScissorRect:MTLScissorRect{17,13,61,59}];quad(e,10,9,100,90,{.9f,.8f,1,1},w,h);
            quad(e,40,30,100,90,{1,.7f,.6f,1},w,h);
        } else for (unsigned i=0;i<2;i++) {
            // Drawn, composited, then drawn and composited again: the second
            // round must see its own pixels over those of the first.
            const float x=(9+21*i)*k,y=(7+25*i)*k;
            [e setScissorRect:MTLScissorRect{unsigned(3*k),unsigned(5*k),unsigned(110*k),unsigned(101*k)}];
            if (kind==Position) {[e setRenderPipelineState:cover];quad(e,0,0,w,h,{.3f,.1f,.2f,.5f},w,h);}
            [e setRenderPipelineState:draw];
            quad(e,x,y,x+60*k,y+50*k,{.9f,.4f,.1f,.8f},w,h);quad(e,x+20*k,y+10*k,x+80*k,y+70*k,{1.4f,.1f,.6f,.5f},w,h);
            [e setRenderPipelineState:merge];
            [e setScissorRect:MTLScissorRect{unsigned((5+i)*k),unsigned((7+2*i)*k),unsigned(99*k),unsigned(93*k)}];
            quad(e,3*k,4*k,120*k,110*k,{.75f,0,0,0},w,h);
        }
        [e endEncoding];
    } else {
        const size_t align=std::max<size_t>([d minimumLinearTextureAlignmentForPixelFormat:MTLPixelFormatA8Unorm],
                                            [d minimumLinearTextureAlignmentForPixelFormat:MTLPixelFormatRGBA16Float]);
        const size_t row=(85+align-1)/align*align;
        auto letters=[d newBufferWithLength:row*115+align options:MTLResourceStorageModeShared];
        for (unsigned y=0;y<115;y++) for (unsigned x=0;x<85;x++) ((uint8_t *)letters.contents)[align+y*row+x]=uint8_t(x*3^y*2);
        auto curve=[d newBufferWithLength:2048 options:MTLResourceStorageModeShared];
        for (unsigned i=0;i<256;i++) for (unsigned c=0;c<4;c++)
            ((_Float16 *)curve.contents)[4*i+c]=_Float16(c==0 ? i*i/65025.f:c==1 ? 1-i/255.f:.5f);
        auto linearTexture=[&](id<MTLBuffer> b,MTLPixelFormat f,unsigned x,unsigned y,size_t at,size_t bytes) {
            auto *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:f width:x height:y mipmapped:NO];
            td.usage=MTLTextureUsageShaderRead;td.storageMode=MTLStorageModeShared;
            auto t=[b newTextureWithDescriptor:td offset:at bytesPerRow:bytes];assert(t);return t;
        };
        auto mask=linearTexture(letters,MTLPixelFormatA8Unorm,85,115,align,row),
             tone=linearTexture(curve,MTLPixelFormatRGBA16Float,256,1,0,2048);
        if (kind!=Linear) legacy(dst,kind>=LinearBound ? curve:nil,kind==LinearWritten);
        auto e=[cb renderCommandEncoderWithDescriptor:pass(dst,kind==Linear ? MTLLoadActionLoad:MTLLoadActionClear)];
        [e setRenderPipelineState:make(@"toned",false)];show(e,image);
        [e setFragmentTexture:mask atIndex:1];[e setFragmentTexture:tone atIndex:3];
        quad(e,10,12,74,76,{},w,h);[e endEncoding];
    }
    [cb commit];
    queueRecord[0]=firstReason;queueRecord[1]=dependencyBits;
    [cb waitUntilCompleted];
    assert(cb.status==MTLCommandBufferStatusCompleted);
    usleep(10000);
    auto out=[d newBufferWithLength:w*h*4 options:MTLResourceStorageModeShared];
    move(dst,out,true);
    std::vector<unsigned> px(w*h);memcpy(px.data(),out.contents,px.size()*4);
    return px;
}
static void batchCases(id<MTLDevice> overlay) {
    static const char *names[]={"many","yield","broken","apart","damage","area","areaprivate","areaordered","masks","plane","planeband","position","own","stored",
        "linear","linearafter","linearbound","linearwritten"};
    struct Case {Batch kind;unsigned gpu,cpu;int jobs,most,fail=0;};
    // GPU and CPU count draws whose pixels the pass keeps, JOBS the fewest
    // jobs and MOST the most requests.
    // A replay blends with XCM's rounding, up to two levels from the Mac.
    const Case all[]={{Many,100,0,100,8},{Yield,100,0,100,200},{Broken,0,100,40,8,40},{Apart,2,0,2,2},{Damage,2,0,2,2},
        {AreaShared,2,0,2,2},{AreaPrivate,2,0,2,2},{AreaOrdered,1,2,1,1},{Masks,5,0,5,5},{Plane,2,0,6,4},{PlaneBand,2,0,6,8},
        {Position,2,0,8,4},{Own,3,0,3,3},{Stored,0,6,0,0},{Linear,1,0,1,1},{LinearOrdered,1,1,1,1},{LinearBound,1,1,1,1},{LinearWritten,0,2,0,0},
        // A failure in a plane nobody keeps, after a finished pass, and at once.
        {Plane,0,6,5,4,5},{AreaPrivate,1,1,2,2,2},{Linear,0,1,1,1,1}};
    unsigned bad=0;
    for (auto &c:all) @autoreleasepool {
        const auto a=batched(agx,c.kind);
        calls=requests=programs=0;sentBytes=destinationBytes=0;firstReason=dependencyBits=0;
        yieldAfter=c.kind==Yield;failAt=c.fail;
        for (auto &v:routeAudit) v.store(0);
        const auto b=batched(overlay,c.kind);
        yieldAfter=failAt=0;
        for (int i=0;i<200 && routeAudit[1]+routeAudit[2]<routeAudit[0];i++) usleep(1000);
        unsigned wrong=0,peak=0;
        for (size_t i=0;i<a.size();i++) for (unsigned s=0;s<32;s+=8) {
            const unsigned e=abs(int((a[i]>>s)&255)-int((b[i]>>s)&255));
            peak=std::max(peak,e);wrong+=e>1u+(c.cpu>2);
        }
        if (wrong && getenv("SURFACE_DIFF")) {
            const size_t w=c.kind<=Broken ? 640:c.kind==PlaneBand ? 2000:128;
            size_t x0=w,x1=0,y0=a.size(),y1=0,shown=0;
            for (size_t i=0;i<a.size();i++) {
                unsigned most=0;
                for (unsigned s=0;s<32;s+=8) most=std::max(most,unsigned(abs(int((a[i]>>s)&255)-int((b[i]>>s)&255))));
                if (most<2) continue;
                x0=std::min(x0,i%w);x1=std::max(x1,i%w);y0=std::min(y0,i/w);y1=std::max(y1,i/w);
                if (shown++%997==0 && shown<9000) fprintf(stderr,"  DIFF %s at %zu,%zu metal %08x ours %08x\n",names[c.kind],i%w,i/w,a[i],b[i]);
            }
            fprintf(stderr,"  DIFF %s box %zu,%zu to %zu,%zu, %zu pixels\n",names[c.kind],x0,y0,x1,y1,shown);
        }
        const bool ok=!wrong && routeAudit[0]==c.gpu && routeAudit[1]==c.gpu && !routeAudit[2] && routeAudit[4]==c.cpu &&
            calls>=c.jobs && requests<=c.most;
        fprintf(stderr,"BATCH %-13s jobs=%d requests=%d programs=%d gpu=%u done=%u cpu=%u sent=%zu rows=%zu first=%04x denied=%04x wrong=%u peak=%u%s\n",
                names[c.kind],calls,requests,programs,routeAudit[0].load(),routeAudit[1].load(),routeAudit[4].load(),sentBytes,destinationBytes,
                queueRecord[0],queueRecord[1],wrong,peak,ok ? "":" UNEXPECTED");
        bad+=!ok;
        // One image for a hundred draws, and rows of the draws only.
        if (c.kind==Many) assert(sentBytes<=size_t(requests)*(200*150*4+4*4096));
        if (c.kind==Damage || c.kind==Apart) assert(destinationBytes<400*1024);
    }
    assert(!bad);
}
int main(int argc,char **argv) {
    @autoreleasepool {
        assert(argc>=3 && argc<=6);agx=MTLCreateSystemDefaultDevice();assert(agx);
        layer=[NSString stringWithContentsOfFile:@(argv[2]) encoding:NSUTF8StringEncoding error:nil];
        program=[NSString stringWithContentsOfFile:[[@(argv[2]) stringByDeletingLastPathComponent] stringByAppendingPathComponent:@"Program.metal"]
                                          encoding:NSUTF8StringEncoding error:nil];
        skyLibrary=argc>3 ? @(argv[3]):@"/System/Library/PrivateFrameworks/SkyLight.framework/Versions/A/Resources/SkyLightShaders.air64.metallib";
        auto *bundle=[NSBundle bundleWithPath:@(argv[1])];assert([bundle load]);
        id<MTLDevice> overlay=(id<MTLDevice>)[(id<Factory>)[[bundle principalClass] alloc] initWithAcceleratorPort:0];
        assert(overlay);
        if (argc>=5 && !getenv("SURFACE_QUEUE")) @autoreleasepool {
            calls=0;
            auto a=systemPair(agx,@(argv[4])),b=systemPair(overlay,@(argv[4]));
            assert(a==b && a==std::vector<unsigned>(4096,0xffff0000) && calls==1);
            fprintf(stderr,"PASS QuartzCore AIR + SkyLight 4096 pixels, one submission\n");
            calls=0;
            auto c=systemPair(agx,@(argv[4]),true),d=systemPair(overlay,@(argv[4]),true);
            assert(c==d && c==a && calls==1);
            fprintf(stderr,"PASS QuartzCore typed constants 4096 pixels, one submission\n");
            calls=0;stores[30]=0;
            auto e=systemPair(agx,@(argv[4]),true,-1,true),f=systemPair(overlay,@(argv[4]),true,-1,true);
            fprintf(stderr,"QuartzCore reductions %u submissions %d first %x %x\n",stores[30].load(),calls,e[0],f[0]);
            assert(e==a && f==e && calls==1 && stores[30]>=2);
            calls=0;
            for (auto &k:stats) k.store(0);
            auto g=systemPair(agx,@(argv[4]),true,-1,2),h=systemPair(overlay,@(argv[4]),true,-1,2);
            fprintf(stderr,"QuartzCore color switch submissions %d first %x %x helpers %u promoted %u\n",
                    calls,g[0],h[0],stats[2].load(),stats[1].load());
            assert(g==a && h==g && calls==1 && stats[1] && stats[2]);
            if (argc==6) {
                calls=0;stores[24]=0;
                auto x=systemPair(agx,@(argv[5]),false,-1,false,true),y=systemPair(overlay,@(argv[5]),false,-1,false,true);
                fprintf(stderr,"RenderBox plane folded %u submissions %d first %x %x\n",stores[24].load(),calls,x[0],y[0]);
                assert(x==a && y==x && calls==1 && stores[24]==1);
                calls=0;
                for (auto &k:stats) k.store(0);
                auto u=systemPair(agx,@(argv[5]),false,-1,false,2),v=systemPair(overlay,@(argv[5]),false,-1,false,2);
                fprintf(stderr,"RenderBox linked switch draws %u submissions %d first %x %x helpers %u promoted %u\n",
                    stats[6].load(),calls,u[0],v[0],stats[2].load(),stats[1].load());
                assert(u==a && v==u && calls==1 && stats[1] && stats[2] && stats[6]);
            }
            for (int i:{0,1,2,3,4}) {
                calls=0;
                auto m=systemPair(agx,@(argv[4]),true,i),n=systemPair(overlay,@(argv[4]),true,i);
                fprintf(stderr,"QuartzCore layout %d submissions %d first %x %x\n",i,calls,m[0],n[0]);
                assert(m==a && n==m && calls==1);
            }
        }
        // SURFACE_QUEUE=report compares any earlier plug-in revision.
        if (const char *only=getenv("SURFACE_QUEUE")) {
            const bool report=!strcmp(only,"report");
            if (!strcmp(only,"trace")) traceCases(overlay);
            if (!strcmp(only,"batch")) batchCases(overlay);
            if (!strcmp(only,"input") || report) inputCases(overlay,report);
            if (!strcmp(only,"queue") || report) queues(overlay,report);
            if (!strncmp(only,"stores",6)) storeCases(overlay,!strcmp(only,"stores-report"));
            if (!strncmp(only,"kept",4)) keptCases(overlay,!strcmp(only,"kept-report"));
            if (!strncmp(only,"reuse",5)) reuseCases(overlay,!strcmp(only,"reuse-report"));
            return 0;
        }
        calls=0;failAt=0;
        auto ah=formats(agx,64),bh=formats(overlay,64);
        assert(ah==bh && calls==2);
        fprintf(stderr,"PASS half4 fragment conversion, two bands\n");
        for(int mode=22;mode<=40;mode++) @autoreleasepool {
            if (mode>28 && mode<34) continue;
            calls=0;failAt=mode==27 ? 2:0;
            auto a=formats(agx,mode),b=formats(overlay,mode);
            unsigned wrong=0;
            for(size_t i=0;i<a.size();i++) if (a[i]!=b[i]) wrong++;
            fprintf(stderr,"format comparison mode %d host submissions %d different bytes %u\n",mode,calls,wrong);
            assert(!wrong && calls==(mode==40 ? 0:mode<24 || mode>=28 ? 1:2));
        }
        unsigned bad=0;
        for(int mode=0;mode<=189;mode++) @autoreleasepool {
            if (mode==64) continue; // half-float case above
            if ((mode>=22 && mode<=28) || (mode>=33 && mode<=40)) continue;
            calls=programs=0;failAt=mode==5 || mode==13 || mode==19 || mode==110 || mode==180 || mode==187 ? 2:0;
            transfers=0;failTransfer=mode==48 ? 2:0;
            destinationBytes=0;
            dependencyBits=firstReason=firstPipeline=0;
            memset(routes,0,sizeof routes);
            for (auto &v:stores) v.store(0);
            for (auto &v:stats) v.store(0);
            for (auto &v:routeAudit) v.store(0);
            for (auto &v:passStats) v.store(0);
            fault=mode==65 ? 1:mode==66 ? 2:mode==68 ? 3:mode==69 ? 4:mode==82 ? 5:0;
            if (mode>=152 && mode<=155) fault=mode-146;
            if (mode==184) fault=7; // source changed before publishing the replacement
            int shader=mode==5 ? 0:mode==6 || mode==7 ? mode-4:mode==13 ? 12:mode;
            auto a=run(agx,shader,mode==5,mode>=6), b=run(overlay,shader,mode==5,mode>=6);
            unsigned wrong=0,peak=0;
            for(unsigned i=0;i<a.size();i++) for(unsigned shift=0;shift<32;shift+=8) {
                unsigned err=abs(int((a[i]>>shift)&255)-int((b[i]>>shift)&255));
                if (err>1) wrong++;
                peak=std::max(peak,err);
            }
            fprintf(stderr,"AIR comparison mode %d host submissions %u unexpected channels %u peak %u\n",mode,calls,wrong,peak);
            if (mode==47 || mode==48) assert(transfers==(mode==47 ? 3:2));
            if (mode==47 || mode==48) {
                assert(routeAudit[29]==(mode==47 ? 3:1) && routeAudit[25]==(mode==47 ? 0:2));
                assert(!routeAudit[26] && !routeAudit[31]);
            }
            if (mode>=145) {
                fprintf(stderr,"paired mode=%d submitted=%d stored=%u fallback=%u load=%u sample=%u external=%u\n",
                    mode,calls,stores[8].load(),routeAudit[4].load(),routeAudit[10].load(),
                    routeAudit[11].load(),routeAudit[13].load());
                if (mode>=161) {
                    fprintf(stderr,"command mode=%d first=%x PSO=%x dependency=%x completed=%u\n",
                            mode,firstReason,firstPipeline,dependencyBits,routeAudit[1].load());
                    if (mode==189) assert(firstReason==0x607 && !firstPipeline);
                    if (mode==161) assert((dependencyBits&0x4200)==0x4200);
                    if (mode==176 || mode==177) assert(programs==1);
                    if (mode==163) assert(dependencyBits&0x800);
                    if (mode==164 || mode==179 || mode==186) assert(dependencyBits&0x400);
                    if (mode==181) assert(dependencyBits&0x1000);
                    if (mode==178 || mode==183) assert((dependencyBits&0xc000)==0xc000);
                    if (mode==184) assert((dependencyBits&0x4080)==0x80);
                    if (mode==186 || mode==187) assert(!(dependencyBits&0x4000));
                    const bool independent=mode>=169 && mode<=177;
                    const bool third=(mode>=178 && mode<=180) || mode==183 || (mode>=185 && mode<=187);
                    const bool rejected=mode==163 || mode==164 ||
                                        mode==181 || mode==184 || mode==186 || mode==187;
                    const unsigned completed=rejected ? 0u:(mode==178 || mode==183 || mode==185 ? 2u:1u);
                    const unsigned fallback=(independent ? 1:third ? 3:2)-completed;
                    assert(!wrong && routeAudit[4]==fallback);
                    // Draws wait for the whole pass, so one that is refused
                    // stops it before anything was sent for the others.
                    unsigned discarded=mode==187 ? 2u:unsigned(mode==180 || mode==184);
                    assert(calls==completed+discarded);
                    assert(stores[8]==(independent ? 0:completed));
                    assert(routeAudit[0]==completed && routeAudit[1]==completed && !routeAudit[2]);
                    // Only the scissored rows, and only as wide as the target.
                    if (mode==162) assert(destinationBytes && destinationBytes<=24*96*4 && b[5*96+10]==b.front());
                    if (mode==178 || mode==183 || mode==185) assert(b[32*96+48]!=0xff606060u);
                    if (mode==167 || mode==168 || mode==182) assert(b.back()==0x38383838);
                    continue;
                }
                if (mode<=148) assert(a.front()==0x97979797 && a.back()==0x38383838);
                if (mode>=156) assert(a.front()==0x38383838 && a[32*96+48]!=a.front());
                if (mode==159) {
                    assert(destinationBytes && destinationBytes<=24*96*4 && b[16*96+48]==b.front() && b[40*96+48]==b.front());
                    fprintf(stderr,"PASS scissored packet %zu bytes for 23 rows, preserved borders\n",destinationBytes);
                }
                unsigned wanted=(mode<=148 || mode>=156);
                assert(!wrong && calls==wanted+(mode==153) && stores[8]==wanted && routeAudit[4]==2-wanted);
                assert(routeAudit[0]==wanted && routeAudit[1]==wanted && !routeAudit[2]);
                continue;
            }
            if (mode>=135) {
                unsigned wanted=(mode==135 || mode==136 || mode==137 || mode==139 || mode==141);
                fprintf(stderr,"ordered mode=%d trials=%u stored=%u fresh=%u unknown=%u fallback=%u\n",
                        mode,calls,stores[8].load(),passStats[26].load(),passStats[27].load(),routeAudit[4].load());
                assert(!wrong && calls==wanted && stores[8]==wanted && routeAudit[4]==2-wanted);
                assert(passStats[wanted ? 26:27]==1);
                if (wanted) assert(routeAudit[0]==1 && routeAudit[1]==1 && !routeAudit[2]);
                continue;
            }
            if (mode>=131 && mode<=134) {
                fprintf(stderr,"native alpha mode=%d submitted=%d compat=%u\n",mode,calls,routeAudit[4].load());
                assert(!wrong && calls==1 && !routeAudit[4] && routeAudit[19]==1);
                continue;
            }
            if (mode==129 || mode==130 || mode==127 || mode==82) {
                for (int w=0;w<200 && routeAudit[1]+routeAudit[2]<routeAudit[0];w++) usleep(1000);
                fprintf(stderr,"AUDIT %u originals=%u done=%u error=%u compat=%u writeOps=%u\n",
                        mode,routeAudit[0].load(),routeAudit[1].load(),routeAudit[2].load(),routeAudit[4].load(),routeAudit[7].load());
                if (mode==130) assert(routeAudit[0]==1 && routeAudit[1]==1 && !routeAudit[4] && routeAudit[20]==1);
                else if (mode==82) assert(routeAudit[2]==1 && !routeAudit[1]);
                else assert(routeAudit[0]==1 && routeAudit[1]==1 && !routeAudit[4]);
            }
            // Verify the path as well as the color. A successful legacy
            // replay must never satisfy the positive submission tests.
            if (mode==53) assert(routes[0] && routes[1] && routes[6] && routes[7]);
            if (mode==54) assert(routes[0] && routes[2] && (routes[5] || routes[3] || routes[7]));
            // 56 differs from 55 only by an ordinary vertex buffer. The
            // clear drops the prefix's pixels, 57 would have to load them.
            if (mode==55 || mode==56) assert(routes[28] && !routes[26]);
            if (mode==57) assert(routes[26] && routes[29]);
            if (mode==58 || mode==59) assert(routes[16] && routes[14]);
            if (mode==61 || mode==62) assert(routes[16]==2);
            if (mode==65 || mode==66) assert(routes[4] && routes[6] && routes[7]==(mode==65));
            if (mode==66) fprintf(stderr,"PASS forced direct read failure, staged copy and safe replay\n");
            if (mode>=67 && mode<=72) {
                fprintf(stderr,"STORE case %d private=%u queued=%u retired=%u forward=%u load=%u replay=%u\n",
                        mode,stores[1].load(),stores[7].load(),stores[8].load(),stores[14].load(),stores[15].load(),routes[29]);
                if (mode==67) assert(routes[7] && stores[1]==1 && stores[8]==1);
                if (mode==68) assert(stores[5]==1 && stores[8]==1);
                if (mode==69) assert(stores[11]==1 && stores[21]==1 && routes[29]);
                if (mode==70) assert(stores[15] && stores[8]==2); // once for each part it needed
                if (mode==71) assert(stores[14]==1 && stores[8]==1 && !routes[6]);
                if (mode==72) assert(!stores[14] && !stores[8]);
                assert(stores[7]==stores[8] && !stores[9]);
            }
            if (mode==82) {
                assert(stores[7]==1 && !stores[8] && stores[9]==1);
                fprintf(stderr,"PASS failed acknowledgement excluded from commits\n");
            }
            if (mode==83) {
                assert(stores[14]==1 && stores[16]==1 && stores[8]==2);
                fprintf(stderr,"PASS ordered private render to sample\n");
            }
            if (mode>=73 && mode<=81) {
                fprintf(stderr,"FLOW case %d id=%u flags=%u multi=%u varying=%u arith=%u\n",
                        mode,stores[24].load(),stores[25].load(),stores[23].load(),stores[27].load(),stores[31].load());
                if (mode==73 || mode==74) assert(stores[24]==1);
                if (mode==75 || mode==76) assert(stores[31]==1);
                if (mode>=77 && mode<=80) assert(stores[25]==1 && stores[23]==1);
                if (mode==81) assert(stores[27]==1);
            }
            if (mode>=84 && mode<=89) {
                fprintf(stderr,"SUB case %d stored=%u ordered=%u frozen=%u load=%u sample=%u\n",
                    mode,stats[15].load(),stats[17].load(),stats[20].load(),stats[22].load(),stats[23].load());
                if (mode<=87) assert(stats[15]==(mode==87 ? 3:1) && stores[8]==stats[15].load());
                if (mode==87) assert(stats[17]==2 && stats[22]==1 && stores[15]);
                if (mode>=88) assert(stats[20]==(mode==88 ? 2:1) && stats[23]==1 && stores[14]==1);
            }
            if (mode>=90) {
                fprintf(stderr,"EXEC case %d tables=%u id=%u arms=%u missing=%u\n",mode,
                        stats[4].load(),stats[5].load(),stats[6].load(),stats[7].load());
                if (mode==93) assert(stats[4] && stats[6]);
                if (mode==95) assert(stats[5] && stats[6]);
                if (mode==94 || mode==96) assert(stats[7]);
            }
            if (mode==102) assert(stats[15]==1 && stores[8]==1);
            if (mode==103) assert(stats[17]==1 && stores[8]==1);
            if (mode==104 || mode==105) assert(stats[21] && !stores[8]);
            if (mode==109 || mode==111) assert(passStats[12]==1);
            if (mode==110) assert(passStats[11]==1 && !passStats[12]);
            if (mode==112) assert(passStats[16]);
            if (mode==113 || mode==115) assert(passStats[20]);
            if (mode==114 || mode==116) assert(passStats[21]);
            if (mode==113) assert(passStats[23]);
            if (mode==115 || mode==116) assert(passStats[22]);
            if (mode==123 || mode==126) assert(passStats[26] && stats[17]==1 && stores[8]==1);
            if (mode==124 || mode==125) assert(passStats[27] && !stores[8]);
            if (mode==87 || mode==88) assert(passStats[25]);
            if (mode==127) assert(passStats[12]==1);
            const int expected=mode==127 ? 2:mode==128 ? 0:mode==124 || mode==125 ? 0:mode==111 ? 3:mode==109 || mode==110 ? 2:
                mode==114 || mode==116 || mode==117 ? 0:mode==101 || mode==104 || mode==105 || mode==107 ? 0:mode==87 ? 3:mode==94 || mode==96 || mode==74 || mode==72 || mode==66 || mode==57 || mode==48 || mode==1 || mode==17 ? 0:
                mode==83 || mode==70 || mode==5 || mode==12 || mode==13 || mode==18 || mode==19 || mode==32 ? 2:1;
            // Layer.metal has no form for these. List every change of route
            // before failing.
            const bool code=mode==63 || mode==81 || mode==122;
            if (wrong || calls!=expected || !!programs!=code) {
                fprintf(stderr,"ROUTE mode %d wrong %u submissions %d programs %d expected %d\n",mode,wrong,calls,programs,expected);
                ++bad;
            }
        }
        assert(!bad);
    }
}
