// SPDX-License-Identifier: GPL-2.0-or-later
// Separate xnulinux overlay. Render-pass interception for the 26C60 bridge.
// Exact pipeline source from SnapMetal 8fe64cb harness/native-texture.m
// with the same pixel-centred vertices as surface-m7/metal_host.py.
#pragma once
#include <cmath>
namespace surface23 {
static NSString *source() {
    return @"#include <metal_stdlib>\nusing namespace metal;\n"
        "vertex float4 vs(uint i [[vertex_id]]) { const float2 p[3]={float2(-0.75,-0.75),float2(0.75,-0.75),float2(0,0.75)}; return float4(p[i],0,1); }\n"
        "fragment float4 fs() { return float4(1,0.25,0.125,1); }\n";
}
static bool pipeline(MTLRenderPipelineDescriptor *d) {
    auto *vs=(XcmFunction *)d.vertexFunction,*fs=(XcmFunction *)d.fragmentFunction;
    if (![vs isKindOfClass:XcmFunction.class] || ![fs isKindOfClass:XcmFunction.class] ||
        !vs->_library || !vs->_library->_s23Source || fs->_library!=vs->_library ||
        vs->_constantValues || fs->_constantValues || ![vs->_name isEqual:@"vs"] ||
        ![fs->_name isEqual:@"fs"] || d.rasterSampleCount!=1 ||
        d.alphaToCoverageEnabled || d.alphaToOneEnabled || !d.rasterizationEnabled ||
        d.depthAttachmentPixelFormat || d.stencilAttachmentPixelFormat ||
        d.colorAttachments[0].blendingEnabled || d.colorAttachments[0].writeMask!=MTLColorWriteMaskAll ||
        d.colorAttachments[0].pixelFormat!=MTLPixelFormatBGRA8Unorm) return false;
    // Metal returns a default descriptor even for vertex_id-only PSOs.
    for (unsigned i=0;i<31;i++) if (d.vertexDescriptor.attributes[i].format!=MTLVertexFormatInvalid)
        return false;
    for (unsigned i=1;i<8;i++) if (d.colorAttachments[i].pixelFormat) return false;
    return true;
}
static thread_local bool drawProbe=false,drawDone=false;
// SnapMetal 8fe64cb separates attachment setup from shader dispatch. Reuse
// xnulinux's ordered buffer->texture command for the load operation. A
// private, GPU-filled stripe can be repeated without reading the destination.
// This is valid for mixed passes as well. Original shaders, fences, texture
// writers and stores are retained. No public resource changes at encode time.
static bool windowServer() {
    static const bool ws=!strcmp(getprogname(),"WindowServer");
    return ws;
}
// SnapMetal 8fe64cb AdrenoResources: read the selected plane, not the
// allocation's overall pitch. Match X1EGopDisplay eaa3489's 16-line &BGA
// accounting only for a known full-size linear desktop. This is a hint.
static unsigned storeLayout(bool bgra, bool yuv, uint32_t format, size_t planes,
                            size_t row, size_t element, size_t bytes) {
    if (yuv || !bgra) return 4;
    if (bytes<11520u*1920u) return 5;
    if (format==0x42475241u) return row==11520 && element==4 ? 1:6;
    if (format!=0x26424741u || !planes) return 7;
    if (element!=1 && element!=4 && element!=1024) return 6;
    return row==11520 ? 2:row==16*11520 ? 3:6;
}
static void stored(XcmTexture *t,unsigned surface,unsigned kinds) {
    if (!active.load() || !windowServer() || !t || !t->_iosurface ||
        t->_width!=2880 || t->_height!=1920 || t->_iosurfacePlane) return;
    IOSurfaceRef s=t->_iosurface;
    const size_t planes=IOSurfaceGetPlaneCount(s);
    const bool bgra=t->_pixelFormat==MTLPixelFormatBGRA8Unorm || t->_pixelFormat==MTLPixelFormatBGRA8Unorm_sRGB;
    uint64_t args[]={IOSurfaceGetID(s),storeLayout(bgra,t->_iosurfaceIsYCbCrBacking,
        IOSurfaceGetPixelFormat(s),planes,
        planes ? IOSurfaceGetBytesPerRowOfPlane(s,0):IOSurfaceGetBytesPerRow(s),
        planes ? IOSurfaceGetBytesPerElementOfPlane(s,0):IOSurfaceGetBytesPerElement(s),
        IOSurfaceGetAllocSize(s)), surface==IOSurfaceGetID(s) ? kinds:0u};
    if (args[0]) IOConnectCallScalarMethod(channel.load(),19,args,3,nullptr,nullptr);
}
static bool clearWord(MTLRenderPassColorAttachmentDescriptor *a, MTLPixelFormat fmt, uint32_t &word, unsigned &bytes) {
    auto c=a.clearColor;
    double values[]={c.red,c.green,c.blue,c.alpha};
    if (fmt==MTLPixelFormatBGRA8Unorm || fmt==MTLPixelFormatBGRA8Unorm_sRGB) std::swap(values[0],values[2]);
    // SnapMetal AdrenoFillCommands: accept an exact repeated FILL32
    // pattern only. Never quantize an extended-range surface to UNORM.
    bytes=4;
    if (fmt==MTLPixelFormatRGBA16Float) {
        if (values[0]!=values[2] || values[1]!=values[3]) return false;
        bytes=8;
        word=0;
        for (unsigned i=0;i<2;i++) {
            if (values[i]==1) word|=0x3c00u<<(16*i);
            else if (values[i]!=0 || std::signbit(values[i])) return false;
        }
        return true;
    }
    if (fmt==MTLPixelFormatR8Unorm || fmt==MTLPixelFormatRG8Unorm) {
        bytes=fmt==MTLPixelFormatR8Unorm ? 1:2;
        for (unsigned i=bytes;i<4;i++) values[i]=values[i%bytes];
    }
    bool srgb=fmt==MTLPixelFormatBGRA8Unorm_sRGB || fmt==MTLPixelFormatRGBA8Unorm_sRGB;
    if (bytes==4 && !srgb && fmt!=MTLPixelFormatBGRA8Unorm && fmt!=MTLPixelFormatRGBA8Unorm) return false;
    word=0;
    for (unsigned i=0;i<4;i++) {
        double v=values[i];
        if (!(v>=0.0 && v<=1.0) || (srgb && i<3 && v!=0 && v!=1)) return false;
        word|=uint32_t(std::nearbyint(v*255.0))<<(i*8);
    }
    return true;
}
static bool attachment(XcmCommandBuffer *cb,MTLRenderPassDescriptor *p) {
    if (drawProbe || !p) return false;
    ++statistics[0];
    auto *a=p.colorAttachments[0];
    auto *t=(XcmTexture *)a.texture;
    if (![t isKindOfClass:XcmTexture.class] || !t->_handle) return false;
    if (t->_iosurface) ++statistics[1];
    if (t->_width==2880 && t->_height==1920) ++statistics[2];
    if (a.loadAction==MTLLoadActionLoad) ++statistics[3];
    if (a.loadAction!=MTLLoadActionClear) return false;
    ++statistics[4];
    uint32_t word=0;
    unsigned bytes=0;
    if (!clearWord(a,t->_pixelFormat,word,bytes)) {++statistics[9];return false;}
    auto skip=[](unsigned why) {++detail[why];return false;};
    // During commit the wrapper drains deferred passes before submitting
    // the XCM handle. A replay can still enqueue the original ordered clear
    // blit in that interval. Never encode after the handle was submitted.
    if (!active.load() || !cb->_handle || (cb->_committed && !cb->_s23Draining)) return skip(0);
    if (!t->_width || !t->_height || t->_width>4096 || t->_height>4096 ||
        (t->_textureType!=MTLTextureType2D && t->_textureType!=MTLTextureType2DArray) ||
        t->_sampleCount!=1 || t->_depth!=1 || !t->_arrayLength ||
        a.slice>=t->_arrayLength || a.level || a.depthPlane ||
        p.renderTargetArrayLength>1) return skip(1);
    if (t->_buffer || t->_iosurfaceIsYCbCrBacking ||
        (t->_options & MTLResourceStorageModeMask)==MTLResourceStorageModeMemoryless)
        return skip(2);
    // A deferred store decision, a depth/stencil buffer or another color
    // attachment need not disqualify the initial clear of attachment zero.
    // Preserve the original store action, pipeline and all subsequent draws.
    if (a.resolveTexture || a.storeActionOptions ||
        (a.storeAction!=MTLStoreActionStore && a.storeAction!=MTLStoreActionUnknown &&
         a.storeAction!=MTLStoreActionDontCare) ||
        (p.renderTargetWidth && p.renderTargetWidth!=t->_width) ||
        (p.renderTargetHeight && p.renderTargetHeight!=t->_height) ||
        p.rasterizationRateMap || p.tileWidth || p.tileHeight || p.imageblockSampleLength ||
        p.threadgroupMemoryLength) return skip(3);
    for (unsigned i=1;i<8;i++) {
        auto *other=p.colorAttachments[i];
        if (!other.texture) continue;
        if (other.texture==a.texture || other.texture.width!=t->_width ||
            other.texture.height!=t->_height || other.level || other.resolveTexture)
            return skip(4);
    }
    for (unsigned i=0;i<4;i++) if (p.sampleBufferAttachments[i].sampleBuffer) return skip(4);
    const size_t pitch=(bytes*t->_width+255)&~size_t(255);
    const size_t rows=std::min<size_t>(t->_height,262144/pitch);
    const size_t n=std::max<size_t>(16384,(pitch*rows+4095)&~size_t(4095));
    auto *b=(XcmBuffer *)[(id<MTLDevice>)cb->_device newBufferWithLength:n options:MTLResourceStorageModeShared];
    if (![b isKindOfClass:XcmBuffer.class] || !b->_handle || b->_fallbackPtr) return skip(5);
    void *ptr=xm2v_buffer_contents(b->_handle);
    if (!ptr) return skip(5);
    size_t got=n;
    uint64_t color=word;
    auto rc=IOConnectCallMethod(channel.load(),11,&color,1,nullptr,0,nullptr,nullptr,ptr,&got);
    if (rc!=KERN_SUCCESS || got!=n) {++statistics[6];return skip(rc==kIOReturnBusy ? 6:5);}
    auto *blit=xm2v_blit_encoder_new(cb->_handle);
    if (!blit) return skip(5);
    [cb retainResource:b];
    bool ok=true;
    for (size_t y=0;y<t->_height && ok;y+=rows) {
        size_t h=std::min<size_t>(rows,t->_height-y);
        ok=xm2v_blit_encoder_copy_buffer_to_texture(blit,b->_handle,0,pitch,pitch*h,
            t->_width,h,1,t->_handle,a.slice,0,0,y,0,0);
    }
    ok=xm2v_blit_encoder_end(blit) && ok;
    if (ok) {++statistics[5];++detail[7];}
    else ++detail[5];
    return ok;
}
static bool simple(MTLRenderPassDescriptor *p) {
    if (!active.load() || !p) return false;
    auto *a=p.colorAttachments[0];
    auto *t=(XcmTexture *)a.texture;
    if (![t isKindOfClass:XcmTexture.class] || !t->_handle || t->_iosurface || t->_buffer ||
        t->_textureType!=MTLTextureType2D || t->_sampleCount!=1 || t->_arrayLength!=1 ||
        t->_depth!=1 || t->_mipLevels!=1 || t->_width>4096 || t->_height>4096 ||
        (t->_pixelFormat!=MTLPixelFormatBGRA8Unorm && t->_pixelFormat!=MTLPixelFormatRGBA8Unorm) ||
        !eligible(t->_width*t->_height*4,t->_options) || (t->_width*t->_height)%1024 ||
        a.loadAction!=MTLLoadActionClear || a.storeAction!=MTLStoreActionStore ||
        a.level || a.slice || a.depthPlane || a.resolveTexture || a.storeActionOptions ||
        p.depthAttachment.texture || p.stencilAttachment.texture || p.visibilityResultBuffer ||
        p.renderTargetArrayLength>1 || p.renderTargetWidth || p.renderTargetHeight ||
        p.rasterizationRateMap || p.tileWidth || p.tileHeight || p.imageblockSampleLength ||
        p.threadgroupMemoryLength || [p getSamplePositions:nullptr count:0]) return false;
    for (unsigned i=1;i<8;i++) if (p.colorAttachments[i].texture) return false;
    for (unsigned i=0;i<4;i++) if (p.sampleBufferAttachments[i].sampleBuffer) return false;
    return true;
}
static bool render(MTLRenderPassDescriptor *p,bool triangle) {
    auto *a=p.colorAttachments[0];
    auto *t=(XcmTexture *)a.texture;
    auto c=a.clearColor;
    double values[]={c.red,c.green,c.blue,c.alpha};
    if (t->_pixelFormat==MTLPixelFormatBGRA8Unorm) std::swap(values[0],values[2]);
    uint64_t word=0;
    for (unsigned i=0;i<4;i++) {
        double v=values[i];
        if (!(v>=0.0 && v<=1.0)) return false;
        word|=uint64_t(std::nearbyint(v*255.0))<<(i*8);
    }
    if (triangle && (t->_pixelFormat!=MTLPixelFormatBGRA8Unorm ||
        t->_width!=64 || t->_height!=64 || word!=0xff4080bf)) return false;
    size_t bytes=t->_width*t->_height*4;
    auto *pixels=malloc(bytes);
    if (!pixels) return false;
    bool ok=false;
    for (unsigned i=0;i<41;i++) {
        size_t done=bytes;
        auto rc=IOConnectCallMethod(channel.load(),triangle ? (drawProbe ? 12:10):11,
            triangle ? nullptr:&word,triangle ? 0:1,nullptr,0,nullptr,nullptr,pixels,&done);
        if (rc==kIOReturnBusy && drawProbe) {usleep(2500);continue;}
        ok=rc==KERN_SUCCESS && done==bytes && xm2v_texture_replace_region(t->_handle,0,0,0,
            t->_width,t->_height,1,0,0,pixels,4*t->_width,bytes);
        break;
    }
    free(pixels);
    if (drawProbe && triangle) drawDone=ok;
    return ok;
}
} // namespace surface23

@interface XcmCommandBuffer (SurfaceRendering)
- (id<MTLRenderCommandEncoder>)s23Legacy:(MTLRenderPassDescriptor *)desc;
@end

// Keep the original command encoder available for mixed passes. The first
// unsupported selector replays the short prefix in order. Both paths defer
// resource writes to commit, including when the command buffer is abandoned.
@interface S23Render : NSObject {
@public
    __weak XcmCommandBuffer *cb;
    MTLRenderPassDescriptor *pass;
    id<MTLRenderPipelineState> state;
    id<MTLRenderCommandEncoder> original;
    BOOL drew,ended;
}
- (id<MTLRenderCommandEncoder>)legacy;
@end
@implementation S23Render
- (id<MTLRenderCommandEncoder>)legacy {
    if (!original) {
        XcmCommandBuffer *buffer=cb;
        buffer->_s23Render=nil;
        original=[buffer s23Legacy:pass];
        if (state) [original setRenderPipelineState:state];
        if (drew) [original drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        if (ended) [original endEncoding];
    }
    return original;
}
- (id)forwardingTargetForSelector:(SEL)sel {return [self legacy];}
- (BOOL)conformsToProtocol:(Protocol *)p {
    return p==@protocol(MTLRenderCommandEncoder) || p==@protocol(MTLCommandEncoder) ||
           [super conformsToProtocol:p];
}
- (void)setRenderPipelineState:(id<MTLRenderPipelineState>)s {
    if (!original && !state && [(id)s isKindOfClass:XcmRenderPipeline.class] &&
        ((XcmRenderPipeline *)s)->_s23Triangle) state=s;
    else [[self legacy] setRenderPipelineState:s];
}
- (void)drawPrimitives:(MTLPrimitiveType)type vertexStart:(NSUInteger)first vertexCount:(NSUInteger)n {
    if (!original && !drew && state && type==MTLPrimitiveTypeTriangle && !first && n==3) drew=YES;
    else [[self legacy] drawPrimitives:type vertexStart:first vertexCount:n];
}
- (void)endEncoding {
    if (original) [original endEncoding];
    ended=YES;
}
@end
#include "SurfaceLayer.h"
namespace surface23 {
static void drain(XcmCommandBuffer *cb,bool gpu) {
    // Detach before any legacy encoder is created: s23Legacy itself
    // flushes pending work. Keep the prefix in order and replay the suffix
    // once after the first unsupported pass or failed private batch.
    S23Layer *last=cb->_s23Render;
    NSMutableArray *prior=cb->_s23Prior;
    if (!last && !prior.count) return;
    cb->_s23Render=nil;
    cb->_s23Prior=nil;
    NSUInteger n=prior.count;
    if (!gpu) ++pipeCounts[Pending];
    for (NSUInteger i=0;i<n+unsigned(last!=nil);i++) {
        S23Layer *layer=i<n ? prior[i]:last;
        bool ok=false;
        if (layer->ops.count) {
            if (!gpu) ++airCounts[28];
            ok=gpu && [layer execute];
        } else if (gpu && layer->ended && simple(layer->pass))
            ok=render(layer->pass,layer->drew);
        if (ok) {
            if (n) ++pipeCounts[QueueOK];
        } else {
            gpu=false;
            ++pipeCounts[Replayed];
            [layer legacy];
        }
    }
}
static void checkRender(id<MTLDevice> dev,io_connect_t port) {
    NSError *error=nil;
    id<MTLLibrary> lib=[dev newLibraryWithSource:source() options:nil error:&error];
    MTLRenderPipelineDescriptor *ps=[MTLRenderPipelineDescriptor new];
    ps.vertexFunction=[lib newFunctionWithName:@"vs"];
    ps.fragmentFunction=[lib newFunctionWithName:@"fs"];
    ps.colorAttachments[0].pixelFormat=MTLPixelFormatBGRA8Unorm;
    id<MTLRenderPipelineState> state=lib && ps.vertexFunction && ps.fragmentFunction ?
        [dev newRenderPipelineStateWithDescriptor:ps error:&error]:nil;
    auto *td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                           width:64 height:64 mipmapped:NO];
    td.usage=MTLTextureUsageRenderTarget;
    td.storageMode=MTLStorageModeShared;
    id<MTLTexture> target=[dev newTextureWithDescriptor:td];
    id<MTLCommandQueue> queue=[dev newCommandQueue];
    id<MTLCommandBuffer> cmd=[queue commandBuffer];
    auto *p=[MTLRenderPassDescriptor renderPassDescriptor];
    p.colorAttachments[0].texture=target;
    p.colorAttachments[0].loadAction=MTLLoadActionClear;
    p.colorAttachments[0].storeAction=MTLStoreActionStore;
    p.colorAttachments[0].clearColor=MTLClearColorMake(.25,.5,.75,1);
    id<MTLRenderCommandEncoder> enc=target && state ? [cmd renderCommandEncoderWithDescriptor:p]:nil;
    drawDone=false;
    if (enc) {
        [enc setRenderPipelineState:state];
        [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [enc endEncoding];
        drawProbe=true;
        [cmd commit];
        drawProbe=false;
        for (unsigned i=0;i<200 && cmd.status<MTLCommandBufferStatusCompleted;i++) usleep(5000);
    }
    bool ok=drawDone && cmd.status==MTLCommandBufferStatusCompleted;
    if (ok) {
        std::vector<uint32_t> px(4096);
        [target getBytes:px.data() bytesPerRow:256 fromRegion:MTLRegionMake2D(0,0,64,64) mipmapLevel:0];
        for (int i=0;i<4096;i++) {
            int x=(i%64)*2-63,y=(i/64)*2-15;
            if (px[i]!=(y>0 && y<96 && 2*abs(x)<y ? 0xffff4020u:0xff4080bfu)) ok=false;
        }
    }
    uint64_t ack=ok;
    IOConnectCallScalarMethod(port,13,&ack,1,nullptr,nullptr);
    os_log(OS_LOG_DEFAULT,"SurfaceMetal r23 render lib=%{public}u pso=%{public}u encoder=%{public}u gpu=%{public}u pixels=%{public}u",
           unsigned(lib!=nil),unsigned(state!=nil),unsigned(enc!=nil),unsigned(drawDone),unsigned(ok));
}
} // namespace surface23
