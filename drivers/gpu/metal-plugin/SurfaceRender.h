// SPDX-License-Identifier: GPL-2.0-or-later
// Separate xnulinux overlay. Render-pass interception for the 26C60 bridge.
// Exact pipeline source from SnapMetal 8fe64cb harness/native-texture.m
// with the same pixel-centred vertices as drivers/gpu/metal_host.py.
#pragma once
#include <cmath>
namespace surface29 {
static NSString *source() {
    return @"#include <metal_stdlib>\nusing namespace metal;\n"
        "vertex float4 vs(uint i [[vertex_id]]) { const float2 p[3]={float2(-0.75,-0.75),float2(0.75,-0.75),float2(0,0.75)}; return float4(p[i],0,1); }\n"
        "fragment float4 fs() { return float4(1,0.25,0.125,1); }\n";
}
static bool pipeline(MTLRenderPipelineDescriptor *d) {
    auto *vs=(XcmFunction *)d.vertexFunction,*fs=(XcmFunction *)d.fragmentFunction;
    if (![vs isKindOfClass:XcmFunction.class] || ![fs isKindOfClass:XcmFunction.class] ||
        !vs->_library || !vs->_library->_s29Source || fs->_library!=vs->_library ||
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
static void stored(XcmTexture *t,unsigned surface,unsigned kinds,unsigned routes,const Cost &cost) {
    if (!active.load() || !windowServer() || !t || !t->_iosurface ||
        t->_width!=2880 || t->_height!=1920 || t->_iosurfacePlane) return;
    IOSurfaceRef s=t->_iosurface;
    const size_t planes=IOSurfaceGetPlaneCount(s);
    const bool bgra=t->_pixelFormat==MTLPixelFormatBGRA8Unorm || t->_pixelFormat==MTLPixelFormatBGRA8Unorm_sRGB;
    uint64_t args[14]={IOSurfaceGetID(s),storeLayout(bgra,t->_iosurfaceIsYCbCrBacking,
        IOSurfaceGetPixelFormat(s),planes,
        planes ? IOSurfaceGetBytesPerRowOfPlane(s,0):IOSurfaceGetBytesPerRow(s),
        planes ? IOSurfaceGetBytesPerElementOfPlane(s,0):IOSurfaceGetBytesPerElement(s),
        IOSurfaceGetAllocSize(s)), surface==IOSurfaceGetID(s) ? kinds:0u, surface==IOSurfaceGetID(s) ? routes:0u};
    if (!args[0]) return;
    // Match the original four-word protocol when no unique owner is known.
    if (surface==args[0] && cost.fields[Cost::Version]) {
        for (unsigned i=0;i<10;i++)
            args[4+i]=cost.fields[i*2]|(uint64_t(cost.fields[i*2+1])<<32);
        if (IOConnectCallScalarMethod(channel.load(),19,args,14,nullptr,nullptr)!=kIOReturnBadArgument) return;
    }
    IOConnectCallScalarMethod(channel.load(),19,args,4,nullptr,nullptr);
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
    if (!active.load() || !cb->_handle || (cb->_committed && !cb->_s29Draining)) return skip(0);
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
} // namespace surface29

@interface XcmCommandBuffer (SurfaceRendering)
- (id<MTLBlitCommandEncoder>)s29LegacyBlit;
- (id<MTLRenderCommandEncoder>)s29Legacy:(MTLRenderPassDescriptor *)desc;
@end

// Blits and draw passes share one ordered list. Create the original encoder
// only on replay. In particular a later blit cannot see an uncommitted draw,
// and a shader cannot read its vertex buffer before a preceding copy.
@interface S29Blits : XcmObject {
@public
    __weak XcmCommandBuffer *cb;
    NSMutableArray *ops;
    id<MTLBlitCommandEncoder> original;
    surface29::PendingImage upload;
    size_t imageSize;
    BOOL ended;
}
- (BOOL)submit:(BOOL)gpu;
@end
@implementation S29Blits
// Match XCM's metadata-only entry points without forcing a replay.
- (id<MTLDevice>)device {XcmCommandBuffer *owner=cb;return owner ? owner->_device:nil;}
- (void)pushDebugGroup:(NSString *)name {(void)name;}
- (void)popDebugGroup {}
- (void)insertDebugSignpost:(NSString *)text {(void)text;}
- (BOOL)conformsToProtocol:(Protocol *)p {
    return p==@protocol(MTLBlitCommandEncoder) || p==@protocol(MTLCommandEncoder) ||
           [super conformsToProtocol:p];
}
// A full, unmodified upload has an exact source at commit. Keep the
// Metal copy itself in the original CB, then let the next private pass
// sample those bytes without waiting on a command we have not submitted.
- (BOOL)forwardUpload:(surface29::PendingImage *)staged {
    XcmCommandBuffer *owner=cb;
    if (!owner || !owner->_s29Draining || !ended || original || ops.count!=1 ||
        !upload.target || !upload.owner || !xm2v_buffer_contents(upload.owner->_handle)) return NO;
    auto *enc=xm2v_blit_encoder_new(owner->_handle);
    if (!enc) return NO;
    auto *t=upload.target;
    bool ok=xm2v_blit_encoder_copy_buffer_to_texture(enc,upload.owner->_handle,upload.offset,
            upload.pitch,imageSize,std::max<NSUInteger>(1,t->_width>>upload.level),
            std::max<NSUInteger>(1,t->_height>>upload.level),1,t->_handle,upload.slice,upload.level,0,0,0,0);
    if (!xm2v_blit_encoder_end(enc) || !ok) return NO;
    surface29::rememberWrite(owner,t,upload.level,upload.slice);
    surface29::audit(surface29::Audit::Forwarded);
    *staged=upload;
    [ops removeAllObjects];
    return YES;
}
- (void)copyFromBuffer:(id<MTLBuffer>)src sourceOffset:(NSUInteger)off
     sourceBytesPerRow:(NSUInteger)row sourceBytesPerImage:(NSUInteger)size sourceSize:(MTLSize)sz
             toTexture:(id<MTLTexture>)dst destinationSlice:(NSUInteger)slice
      destinationLevel:(NSUInteger)level destinationOrigin:(MTLOrigin)origin {
    [self copyFromBuffer:src sourceOffset:off sourceBytesPerRow:row sourceBytesPerImage:size
          sourceSize:sz toTexture:dst destinationSlice:slice destinationLevel:level
          destinationOrigin:origin options:MTLBlitOptionNone];
}
- (void)copyFromBuffer:(id<MTLBuffer>)src sourceOffset:(NSUInteger)off
     sourceBytesPerRow:(NSUInteger)row sourceBytesPerImage:(NSUInteger)size sourceSize:(MTLSize)sz
             toTexture:(id<MTLTexture>)dst destinationSlice:(NSUInteger)slice
      destinationLevel:(NSUInteger)level destinationOrigin:(MTLOrigin)origin options:(MTLBlitOption)options {
    XcmTexture *t=(XcmTexture *)dst;
    XcmBuffer *b=(XcmBuffer *)src;
    surface29::Operation op=^bool(id<MTLBlitCommandEncoder> e) {
        if (!e) return false;
        [e copyFromBuffer:src sourceOffset:off sourceBytesPerRow:row sourceBytesPerImage:size
                sourceSize:sz toTexture:dst destinationSlice:slice destinationLevel:level
                destinationOrigin:origin options:options];
        return true;
    };
    // SnapMetal's bounded row rule, narrowed to one non-aliased base
    // level. No forwarding of partial, planar, compressed or NoCopy input.
    if (original || ended || ops.count || options || origin.x || origin.y || origin.z ||
        ![b isKindOfClass:XcmBuffer.class] || !b->_handle || b->_fallbackPtr ||
        (b->_options&MTLResourceStorageModeMask)!=MTLResourceStorageModeShared ||
        ![t isKindOfClass:XcmTexture.class] || !t->_handle || !surface29::privateStorage(t) ||
        surface29::allocation(t)->_buffer || surface29::allocation(t)->_iosurface ||
        level>=t->_mipLevels || level>31 || slice>=t->_arrayLength || t->_sampleCount!=1 || t->_depth!=1 ||
        (t->_textureType!=MTLTextureType2D && t->_textureType!=MTLTextureType2DArray) ||
        (t->_pixelFormat!=MTLPixelFormatBGRA8Unorm &&
        t->_pixelFormat!=MTLPixelFormatRGBA8Unorm && t->_pixelFormat!=MTLPixelFormatRGBA16Float) ||
        sz.width!=std::max<NSUInteger>(1,t->_width>>level) ||
        sz.height!=std::max<NSUInteger>(1,t->_height>>level) || sz.depth!=1 ||
        sz.width>4096 || sz.height>4096 || row<sz.width*(t->_pixelFormat==MTLPixelFormatRGBA16Float ? 8:4) ||
        row>65536 || row%256 || off%256 || size!=row*sz.height ||
        off>b->_length || size>b->_length-off) {
        op([self legacy]);return;
    }
    [cb retainResource:t];[cb retainResource:b];
    upload={t,b,off,row,true,level,slice};
    imageSize=size;
    [ops addObject:[op copy]];
}
- (BOOL)submit:(BOOL)gpu {
    // Copy/fill is synchronous for each successful shared range. Replay
    // only the remaining suffix. Never re-read an overwritten source.
    for (surface29::Operation op in ops) {
        if (gpu && op(nil)) {
            ++surface29::diagCounts[surface29::Run];
            if (!surface29::blitProbe) surface29::audit(surface29::Audit::GpuBlit);
            if (!surface29::blitProbe)
                surface29::note(surface29::windowServer() ? surface29::PathStat::Blits:surface29::PathStat::AppBlits);
            continue;
        }
        gpu=NO;
        if (!original) original=[cb s29LegacyBlit];
        if (!original) {os_log_error(OS_LOG_DEFAULT,"SurfaceMetal rc32 blit unavailable");break;}
        op(original);
        ++surface29::diagCounts[surface29::Replay];
    }
    [ops removeAllObjects];
    if (ended && original) [original endEncoding];
    return gpu;
}
- (id<MTLBlitCommandEncoder>)legacy {
    if (!original) {
        original=[cb s29LegacyBlit];
        [self submit:NO];
    }
    return original;
}
- (id)forwardingTargetForSelector:(SEL)sel {return [self legacy];}
- (void)copyFromBuffer:(id<MTLBuffer>)src sourceOffset:(NSUInteger)so
              toBuffer:(id<MTLBuffer>)dst destinationOffset:(NSUInteger)off size:(NSUInteger)n {
    auto *a=(XcmBuffer *)src,*b=(XcmBuffer *)dst;
    if (original || ended || ops.count>=64 || a==b ||
        !surface29::range(a,so,n) || !surface29::range(b,off,n)) {
        [[self legacy] copyFromBuffer:src sourceOffset:so toBuffer:dst destinationOffset:off size:n];return;
    }
    [cb retainResource:a];[cb retainResource:b];
    surface29::Operation op=^bool(id<MTLBlitCommandEncoder> e) {
        if (!e) return surface29::perform(a,so,b,off,n,0);
        [e copyFromBuffer:src sourceOffset:so toBuffer:dst destinationOffset:off size:n];return true;
    };
    [ops addObject:[op copy]];
}
- (void)fillBuffer:(id<MTLBuffer>)buf range:(NSRange)range value:(uint8_t)value {
    XcmBuffer *b=(XcmBuffer *)buf;
    if (original || ended || ops.count>=64 || !surface29::range(b,range.location,range.length)) {
        [[self legacy] fillBuffer:buf range:range value:value];return;
    }
    [cb retainResource:b];
    surface29::Operation op=^bool(id<MTLBlitCommandEncoder> e) {
        if (!e) return surface29::perform(nil,0,b,range.location,range.length,value);
        [e fillBuffer:buf range:range value:value];return true;
    };
    [ops addObject:[op copy]];
}
- (void)endEncoding {
    if (ended) return;
    ended=YES;
    if (original) {[original endEncoding];return;}
    XcmCommandBuffer *owner=cb;
    if (!owner || !ops.count) return;
    surface29::enqueue(owner,self,ops.count);
    ++surface29::diagCounts[surface29::Blit];
}
@end

// Keep the original command encoder available for mixed passes. The first
// unsupported selector replays the short prefix in order. Both paths defer
// resource writes to commit, including when the command buffer is abandoned.
@interface S29Render : XcmObject {
@public
    __weak XcmCommandBuffer *cb;
    MTLRenderPassDescriptor *pass;
    id<MTLRenderPipelineState> state;
    id<MTLRenderCommandEncoder> original;
    BOOL drew,ended;
}
- (id<MTLRenderCommandEncoder>)legacy;
@end
@implementation S29Render
// Match XCM's metadata-only entry points without forcing a replay.
- (id<MTLDevice>)device {XcmCommandBuffer *owner=cb;return owner ? owner->_device:nil;}
- (void)pushDebugGroup:(NSString *)name {(void)name;}
- (void)popDebugGroup {}
- (void)insertDebugSignpost:(NSString *)text {(void)text;}
- (id<MTLRenderCommandEncoder>)legacy {
    if (!original) {
        XcmCommandBuffer *buffer=cb;
        buffer->_s29Render=nil;
        original=[buffer s29Legacy:pass];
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
        ((XcmRenderPipeline *)s)->_s29Triangle) state=s;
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
namespace surface29 {
// The pixels of S are on their way.
static void offer(const Store &s) {
    if (s.originals) audit(Audit::Offered,s.originals);
    track(OutStat::Queued,s.jobs);
}
// One store, or its pass once more by XCM. PREPARE makes everything visible
// that such a replay may read.
template<class Prepare> static bool settle(XcmCommandBuffer *cb,const Store &s,Prepare prepare) {
    {
        Timed timer{cb->_s30Cost,Cost::Upload};
        if (encodeStore(cb,s)) {offer(s);return true;}
    }
    prepare();
    cb->_s29OrderedJobs-=s.jobs;cb->_s29MixedJobs-=s.mixed;
    cb->_s30Originals-=s.originals;
    track(OutStat::Discard,s.jobs);
    ++airCounts[23];
    auto &cost=cb->_s30Cost;
    cost.add(Cost::Replayed,1);
    cost.first(Cost::Other,0,cost.detail() ?: unsigned(Cost::Submission));
    ++pipeCounts[Replayed];note(PathStat::Replay);
    countPass(PassStat::Replay);why(Why::Replay);
    Timed timer{cost,Cost::Replay};
    [s.layer legacy];
    return false;
}
static void settleStores(XcmCommandBuffer *cb) {
    if (cb->_s33Stores.empty()) return;
    // A replay opens an encoder, which comes back here.
    auto all=std::move(cb->_s33Stores);
    cb->_s33Stores.clear();
    for (size_t i=0;i<all.size();i++) {
        const auto turn=all[i].turn;
        const bool ok=settle(cb,all[i],[&] {
            // XCM reads the attachment and any image from the textures. So all
            // earlier stores are of use after all, also those which only a
            // later pass covers. Nothing related to them was stored since.
            std::vector<Store> early;
            for (size_t k=i;k<all.size();k++) {
                auto &c=all[k].covered;
                size_t n=0;
                while (n<c.size() && c[n].turn<turn) n++;
                early.insert(early.end(),std::make_move_iterator(c.begin()),std::make_move_iterator(c.begin()+n));
                c.erase(c.begin(),c.begin()+n);
            }
            std::sort(early.begin(),early.end(),[](const Store &a,const Store &b) {return a.turn<b.turn;});
            for (auto &old:early) settle(cb,old,[] {});
        });
        if (!ok) continue;
        observe(ExecStat::Mem,unsigned(all[i].covered.size())); // stores left out
        for (auto &old:all[i].covered) offer(old);
    }
}
// Every site so far, at most once in five seconds and only after a change.
// Read from the unified log after a run: the kernel journal has no room.
static void reportSites() {
    static std::atomic<uint64_t> last{0};
    static std::atomic<unsigned> reported{0},sequence{0};
    const uint64_t now=clock_gettime_nsec_np(CLOCK_UPTIME_RAW),period=5000000000ull;
    uint64_t was=last.load();
    const unsigned total=sites.total.load()+names.total.load();
    if ((was && now-was<period) || total==reported.load() || !last.compare_exchange_strong(was,now)) return;
    reported.store(total);
    const unsigned id=++sequence,lost=sites.lost.load();
    unsigned part=0;
    sites.report(800,[&](const std::string &text) {
        os_log(OS_LOG_DEFAULT,"SurfaceMetal rc32 sites seq=%{public}u part=%{public}u events=%{public}u lost=%{public}u%{public}s",id,part++,total,lost,text.c_str());
    });
    // " NAME=WAITED+OPENED" for each selector that was passed on.
    std::string calls;
    for (auto &row:names.rows) if (SEL name=row.name.load()) {
        char item[96];
        snprintf(item,sizeof(item)," %.60s=%u+%u",sel_getName(name),row.waited.load(),row.opened.load());
        if (calls.size()+strlen(item)<800) calls+=item;
    }
    if (!calls.empty())
        os_log(OS_LOG_DEFAULT,"SurfaceMetal rc32 calls seq=%{public}u lost=%{public}u%{public}s",id,names.lost.load(),calls.c_str());
}
static void drain(XcmCommandBuffer *cb,bool gpu) {
    // Detach before any legacy encoder is created: s29Legacy itself
    // flushes pending work. Keep the prefix in order and replay the suffix
    // once after the first unsupported pass or failed private batch.
    S29Layer *last=cb->_s29Render;
    NSMutableArray *prior=cb->_s29Prior;
    if (!last && !prior.count) return;
    cb->_s29Render=nil;
    cb->_s29Prior=nil;
    cb->_s30QueuedOps=0;
    NSUInteger n=prior.count;
    if (!gpu) {++pipeCounts[Pending];note(PathStat::Pending);}
    // Recheck completion once, without blocking commit on another queue.
    // This CB already owns one pending slot. No speculative access after
    // an untracked prefix, even when that slot is the last one left.
    if (!gpu && cb->_s29Draining && !cb->_s29Mixed) {
        observe(ExecStat::Wait);
        // One bounded admission retry only for a pending LOAD on a
        // clean prefix. The other completion path does not lock this CB.
        // No queue locks, no device waits and no waits on event producers.
        if (!cb->_s29Blocked && pending.load()>1 && last && !last->replayOnly &&
            last->pass.colorAttachments[0].loadAction==MTLLoadActionLoad) {
            why(Why::Deferred);
            auto start=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
            for (unsigned i=0;i<4 && pending.load()>1;i++) {
                if (clock_gettime_nsec_np(CLOCK_UPTIME_RAW)-start>=400000) break;
                usleep(60);
            }
        }
        if (pending.load()==1) {gpu=true;observe(ExecStat::Ready);}
        else why(Why::Busy);
    }
    if (cb->_s29Mixed) gpu=false;
    // Only within this drain. Preserve all known producers through
    // intervening private writes, newest first. Entries are linked by
    // address, so allocate one per encoder and never resize.
    PendingImage staged;
    const PendingImage none;
    std::vector<PendingImage> history(n+unsigned(last!=nil));
    // State 4, once for each command: how many passes and uploads it has
    // (np), and the position of the first one that was replayed (ix), or
    // that none was (al).
    bool replayed=false;
    sites.add(4,Sites::code("np",unsigned(std::min<NSUInteger>(n+unsigned(last!=nil),255))));
    for (NSUInteger i=0;i<n+unsigned(last!=nil);i++) {
        id item=i<n ? prior[i]:last;
        const PendingImage *prev=nullptr;
        if (staged.target) {
            history[i]=staged;
            prev=&history[i];
        }
        if ([item isKindOfClass:S29Blits.class]) {
            settleStores(cb);
            bool tracked=gpu || (staged.buffersSafe && !cb->_s29Blocked);
            staged={};
            if (tracked && [(S29Blits *)item forwardUpload:&staged]) {
                gpu=false;staged.previous=prev;observe(ExecStat::Frozen);
            } else gpu=[(S29Blits *)item submit:gpu];
            continue;
        }
        S29Layer *layer=item;
        bool ok=false;
        if (layer->ops.count) {
            if (!gpu) ++airCounts[28];
            bool split=!gpu && cb->_s29Draining && !cb->_s29Blocked && !layer->replayOnly;
            if (split) {note(PathStat::Split);observe(ExecStat::Split);}
            if (split) cb->_s30Cost.add(Cost::Split,1);
            if (split && staged.target) track(OutStat::Chain);
            if (!gpu && !split) track(OutStat::Late);
            lastRefusal=0;
            Sites::first=0;
            ok=(gpu || split) && [layer executeOrdered:split after:prev ?: &none into:&staged];
            // Not tried: the command was not draining, an earlier pass cut
            // its history, or this pass has a pipeline that cannot run here.
            sites.add(ok ? 3:gpu ? 0:split ? 1:2,
                      ok ? Sites::code("ok",gpu ? 0:1):gpu || split ? Sites::first ?: Sites::code("??",0):
                      Sites::code("nt",!cb->_s29Draining ? 1:cb->_s29Blocked ? 2:3));
        } else {
            const bool tried=gpu && layer->ended && simple(layer->pass);
            if (tried) ok=render(layer->pass,layer->drew);
            sites.add(ok ? 3:gpu ? 0:2,Sites::code(ok ? "ok":"no",ok ? 2:!gpu ? 4:!layer->ended ? 5:tried ? 7:6));
        }
        if (ok) {
            if (n) ++pipeCounts[QueueOK];
            if (cb->_s29Blocked) {staged={};gpu=false;}
            if (staged.target) {
                if (!gpu) observe(ExecStat::Order);
                staged.previous=prev;
                gpu=false;
            }
        } else {
            auto &cost=cb->_s30Cost;
            cost.add(Cost::Replayed,1);
            const auto cause=layer->replayOnly ? Cost::Unsupported:cb->_s29Blocked ? Cost::Barrier:
                !cb->_s29Draining ? Cost::Early:cost.fields[Cost::Denied] ? Cost::Dependency:Cost::Other;
            // A dependency has a detail only if the prefix itself was lost.
            unsigned detail=cause==Cost::Unsupported ||
                (cause==Cost::Dependency && !(cost.fields[Cost::Denied]&Cost::Prefix)) ? 0:cost.detail();
            if (cause==Cost::Early && !detail) detail=Cost::LegacyPass;
            if (cause==Cost::Other && !detail) detail=lastRefusal;
            cost.first(cause,layer->firstReject,detail);
            if (!replayed) sites.add(4,Sites::code("ix",unsigned(std::min<NSUInteger>(i,255))));
            replayed=true;
            gpu=false;
            staged={};
            ++pipeCounts[Replayed];note(PathStat::Replay);
            countPass(PassStat::Replay);
            why(Why::Replay);
            settleStores(cb);
            Timed timer{cost,Cost::Replay};
            [layer legacy];
        }
    }
    settleStores(cb);
    if (!replayed) sites.add(4,Sites::code("al",0));
    reportSites();
}
// Why the next encoder cannot join the deferred queue. Zero if it can.
static unsigned queueFull(XcmCommandBuffer *cb) {
    S29Layer *last=cb->_s29Render;
    if (last && !last->ended) return Cost::Unended;
    if (last && last->original) return Cost::Converted;
    if (cb->_s29Prior.count+unsigned(last!=nil)>=Cost::MaxEncoders) return Cost::QueueEncoders;
    return cb->_s30QueuedOps+(last ? last->ops.count:0)>=Cost::MaxOps ? unsigned(Cost::QueueOps):0u;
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
    // XCM signals its completion handlers after synchronizing shared
    // resources. A submitted command is not a completed texture store.
    // As in checkBlit, wait only on the diagnostic worker. Never resubmit
    // a command after timeout, and never read an outstanding target.
    drawDone=false;
    countPass(PassStat::Probe);
    auto signal=dispatch_semaphore_create(0);
    uint64_t begin=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    bool timeout=false;
    if (enc && signal) {
        [cmd addCompletedHandler:^(id<MTLCommandBuffer>) {dispatch_semaphore_signal(signal);}];
        [enc setRenderPipelineState:state];
        [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [enc endEncoding];
        drawProbe=true;
        [cmd commit];
        drawProbe=false;
        if (dispatch_semaphore_wait(signal,dispatch_time(DISPATCH_TIME_NOW,NSEC_PER_SEC))) {
            countPass(PassStat::Slow);
            timeout=dispatch_semaphore_wait(signal,dispatch_time(DISPATCH_TIME_NOW,5*NSEC_PER_SEC))!=0;
        }
    }
    uint64_t elapsed=(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)-begin)/1000000;
    countPass(PassStat::Wait,elapsed>60000 ? 60000:unsigned(elapsed));
    unsigned status=unsigned(cmd.status),wrong=0;
    if (!drawDone) countPass(PassStat::NoDraw);
    if (timeout) countPass(PassStat::Timeout);
    else if (status!=MTLCommandBufferStatusCompleted) countPass(PassStat::CmdError);
    bool ok=drawDone && !timeout && status==MTLCommandBufferStatusCompleted;
    if (ok) {
        std::vector<uint32_t> px(4096);
        [target getBytes:px.data() bytesPerRow:256 fromRegion:MTLRegionMake2D(0,0,64,64) mipmapLevel:0];
        for (int i=0;i<4096;i++) {
            int x=(i%64)*2-63,y=(i/64)*2-15;
            wrong+=px[i]!=(y>0 && y<96 && 2*abs(x)<y ? 0xffff4020u:0xff4080bfu);
        }
        if (wrong) {ok=false;countPass(PassStat::Mismatch,wrong);}
        else countPass(PassStat::OK);
    }
    uint64_t ack=ok;
    IOConnectCallScalarMethod(port,13,&ack,1,nullptr,nullptr);
    os_log(OS_LOG_DEFAULT,"SurfaceMetal rc32 render lib=%{public}u pso=%{public}u encoder=%{public}u gpu=%{public}u pixels=%{public}u status=%{public}u timeout=%{public}u waitms=%{public}llu mismatch=%{public}u",
           unsigned(lib!=nil),unsigned(state!=nil),unsigned(enc!=nil),unsigned(drawDone),unsigned(ok),
           status,unsigned(timeout),(unsigned long long)elapsed,wrong);
}
} // namespace surface29
