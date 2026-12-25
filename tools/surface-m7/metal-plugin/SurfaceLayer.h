// SPDX-License-Identifier: GPL-2.0-or-later
// XCM render adapter. All bindings are owned by the command buffer, and
// output stays in a private image until every draw of the pass has retired.
#pragma once
namespace surface20 {
static const air::Reader *llvmReader=nullptr;
static void loadReader(const char *path) {
    // Resolve only inside the companion XCM bundle already opened by XCM.
    static dispatch_once_t once;
    if (path && *path) dispatch_once(&once,^{
        static air::Reader api(dlopen(path,RTLD_LOCAL|RTLD_LAZY|RTLD_NOLOAD));
        if (api.ready) llvmReader=&api;
    });
}
static bool lower(MTLRenderPipelineDescriptor *d,XcmRenderPipeline *state) {
    ++airCounts[0];
    auto fail=[](unsigned i) {++airCounts[i];return false;};
    auto *v=(XcmFunction *)d.vertexFunction,*f=(XcmFunction *)d.fragmentFunction;
    auto *rt=d.colorAttachments[0];
    if (!llvmReader || ![v isKindOfClass:XcmFunction.class] || ![f isKindOfClass:XcmFunction.class] ||
        v->_constantValues || f->_constantValues || d.rasterSampleCount!=1 ||
        d.alphaToCoverageEnabled || d.alphaToOneEnabled || !d.rasterizationEnabled ||
        d.depthAttachmentPixelFormat || d.stencilAttachmentPixelFormat ||
        rt.writeMask!=MTLColorWriteMaskAll ||
        (rt.pixelFormat!=MTLPixelFormatBGRA8Unorm && rt.pixelFormat!=MTLPixelFormatRGBA8Unorm))
        return fail(3);
    if (rt.blendingEnabled && (rt.rgbBlendOperation!=MTLBlendOperationAdd ||
        rt.alphaBlendOperation!=MTLBlendOperationAdd || rt.sourceRGBBlendFactor!=MTLBlendFactorOne ||
        rt.sourceAlphaBlendFactor!=MTLBlendFactorOne ||
        rt.destinationRGBBlendFactor!=MTLBlendFactorOneMinusSourceAlpha ||
        rt.destinationAlphaBlendFactor!=MTLBlendFactorOneMinusSourceAlpha)) return fail(3);
    for (unsigned i=1;i<8;i++) if (d.colorAttachments[i].pixelFormat) return fail(3);
    auto &plan=state->_s20Program;
    for (unsigned i=0;i<2;i++) {
        XcmFunction *fn=i ? f:v;
        NSData *bc=xcmExtractFunctionBitcode(fn);
        auto &api=*const_cast<air::Reader *>(llvmReader);
        air::Module module(api);
        if (!bc || !module.parse((const char *)bc.bytes,bc.length,(fn->_sourceName ?: fn->_name).UTF8String,!i) ||
            !(i ? module.fragment(plan):module.vertex(plan))) return fail(i+1);
    }
    state->_s20Layout=[d.vertexDescriptor copy];
    state->_s20Format=rt.pixelFormat;
    return true;
}
static bool usable(XcmTexture *t) {
    if (![t isKindOfClass:XcmTexture.class] || !t->_handle || t->_iosurfacePlane ||
        t->_iosurfaceIsYCbCrBacking || !t->_width || !t->_height || t->_width>4096 || t->_height>4096 ||
        t->_width*t->_height>2880*1920 || t->_sampleCount!=1 || t->_textureType!=MTLTextureType2D ||
        t->_depth!=1 || t->_mipLevels!=1 || t->_arrayLength!=1 ||
        (t->_options&MTLResourceStorageModeMask)==MTLResourceStorageModeMemoryless ||
        (t->_pixelFormat!=MTLPixelFormatBGRA8Unorm && t->_pixelFormat!=MTLPixelFormatRGBA8Unorm)) return false;
    // XCM also uses a buffer for imported IOSurface pages. Restrict that
    // case to plane zero of a linear BGRA surface. All accesses still use
    // the texture interface and the existing IOSurface writer tracking.
    if (t->_buffer || t->_iosurfaceInPlace) {
        IOSurfaceRef surface=t->_iosurface;
        if (!surface || !t->_iosurfaceInPlace || !t->_buffer || !t->_buffer->_handle ||
            t->_pixelFormat!=MTLPixelFormatBGRA8Unorm) return false;
        const size_t planes=IOSurfaceGetPlaneCount(surface);
        const uint32_t format=IOSurfaceGetPixelFormat(surface);
        const size_t row=planes ? IOSurfaceGetBytesPerRowOfPlane(surface,0):IOSurfaceGetBytesPerRow(surface);
        const size_t bpe=planes ? IOSurfaceGetBytesPerElementOfPlane(surface,0):IOSurfaceGetBytesPerElement(surface);
        if (format==0x26424741) {
            if (t->_width!=2880 || t->_height!=1920 ||
                storeLayout(true,false,format,planes,row,bpe,IOSurfaceGetAllocSize(surface))!=2) return false;
        } else if (format!=0x42475241 || bpe!=4 || row<t->_width*4 ||
                   row>IOSurfaceGetAllocSize(surface)/t->_height) return false;
    }
    auto s=t->_swizzle;
    return s.red==MTLTextureSwizzleRed && s.green==MTLTextureSwizzleGreen &&
        s.blue==MTLTextureSwizzleBlue && s.alpha==MTLTextureSwizzleAlpha;
}
static bool candidate(MTLRenderPassDescriptor *p) {
    if (!active.load() || !p) return false;
    auto *a=p.colorAttachments[0];
    auto *t=(XcmTexture *)a.texture;
    if (!usable(t) || t->_width>2880 || t->_height>1920 || a.resolveTexture || a.level || a.slice ||
        a.depthPlane || a.storeActionOptions || a.storeAction!=MTLStoreActionStore ||
        (a.loadAction!=MTLLoadActionClear && a.loadAction!=MTLLoadActionLoad &&
         a.loadAction!=MTLLoadActionDontCare) || p.depthAttachment.texture || p.stencilAttachment.texture ||
        p.visibilityResultBuffer || p.renderTargetArrayLength>1 ||
        (p.renderTargetWidth && p.renderTargetWidth!=t->_width) ||
        (p.renderTargetHeight && p.renderTargetHeight!=t->_height) ||
        p.rasterizationRateMap || p.tileWidth || p.tileHeight || p.imageblockSampleLength ||
        p.threadgroupMemoryLength || [p getSamplePositions:nullptr count:0]) return false;
    for (unsigned i=1;i<8;i++) if (p.colorAttachments[i].texture) return false;
    for (unsigned i=0;i<4;i++) if (p.sampleBufferAttachments[i].sampleBuffer) return false;
    return true;
}
struct Binding {
    XcmBuffer *buffer=nil;
    NSData *bytes=nil;
    size_t offset=0;
    bool read(size_t start,void *out,size_t count) const {
        size_t n=bytes.length;
        const void *ptr=bytes.bytes;
        if (buffer) {
            if (![buffer isKindOfClass:XcmBuffer.class] || !buffer->_handle || buffer->_fallbackPtr ||
                (buffer->_options&MTLResourceStorageModeMask)!=MTLResourceStorageModeShared) return false;
            n=buffer->_length;ptr=xm2v_buffer_contents(buffer->_handle);
        }
        if (!ptr || offset>n || start>n-offset || count>n-offset-start) return false;
        memcpy(out,(const char *)ptr+offset+start,count);
        return true;
    }
};
static bool textureRead(XcmTexture *t,void *dst,size_t row) {
    if (t->_iosurface) [t syncFromIOSurfaceIfNeeded];
    return xm2v_texture_get_bytes(t->_handle,dst,row,row*t->_height,0,0,0,t->_width,t->_height,1,0,0);
}
struct Batch {
    XcmRenderPipeline *pipeline=nil;
    XcmTexture *target=nil, *textures[31]{};
    XcmSampler *samplers[31]{};
    Binding vertex[31]{},fragment[31]{};
    MTLViewport vp{};
    MTLScissorRect clip{};
    static constexpr size_t pitch=11520;
    size_t extent=0;
    unsigned jobs=0,kinds=0;
    std::vector<unsigned> image,packet;
    bool setup(MTLRenderPassDescriptor *pass) {
        auto *a=pass.colorAttachments[0];
        target=(XcmTexture *)a.texture;
        vp={0,0,double(target->_width),double(target->_height),0,1};
        clip={0,0,target->_width,target->_height};
        extent=pitch*target->_height;
        uint32_t word=0;unsigned bytes=0;
        if (a.loadAction==MTLLoadActionClear && !clearWord(a,target->_pixelFormat,word,bytes)) return false;
        image.assign(extent/4,word);
        return a.loadAction!=MTLLoadActionLoad || textureRead(target,image.data(),pitch);
    }
    bool read(air::Ref r,bool fs,unsigned index,float &value) const {
        if (r.kind==air::Number) {value=r.number;return true;}
        if (r.slot>=31) return false;
        size_t off=r.offset,slot=r.slot,stride=r.stride;
        if (r.kind==air::Attr && !fs) {
            auto *a=pipeline->_s20Layout.attributes[slot];
            if (!a || a.bufferIndex>=31 || a.offset>65535 || a.format<MTLVertexFormatFloat ||
                a.format>MTLVertexFormatFloat4 || off/4>unsigned(a.format-MTLVertexFormatFloat)) return false;
            auto *layout=pipeline->_s20Layout.layouts[a.bufferIndex];
            if (layout.stepFunction!=MTLVertexStepFunctionPerVertex || layout.stepRate!=1 ||
                !layout.stride || layout.stride>65536 || a.offset+off+4>layout.stride) return false;
            off+=a.offset;stride=layout.stride;slot=a.bufferIndex;
        } else if (r.kind!=air::Buffer) return false;
        auto &binding=(fs ? fragment:vertex)[slot];
        if ((target->_buffer && binding.buffer==target->_buffer) ||
            !binding.read(off+index*stride,&value,4)) return false;
        return std::isfinite(value);
    }
    bool draw(MTLPrimitiveType type,NSUInteger first,NSUInteger count,XcmBuffer *idx,
              MTLIndexType indexType,NSUInteger offset,NSInteger base) {
        if (!pipeline || !pipeline->_s20Eligible || pipeline->_s20Format!=target->_pixelFormat ||
            (idx && idx==target->_buffer) ||
            (type!=MTLPrimitiveTypeTriangle && type!=MTLPrimitiveTypeTriangleStrip) ||
            (type==MTLPrimitiveTypeTriangle ? (count!=3 && count!=6):count!=4) || jobs>=32 ||
            first>0xffffffffu-6 || base<-0xffffffffLL || base>0xffffffffLL ||
            clip.x>=target->_width || clip.y>=target->_height || !clip.width || !clip.height ||
            clip.width>target->_width-clip.x || clip.height>target->_height-clip.y ||
            vp.znear!=0 || vp.zfar!=1 || !(vp.originX>=0 && vp.originY>=0 && vp.width>0 && vp.height>0 &&
            vp.width+vp.originX<=target->_width && vp.height+vp.originY<=target->_height)) return false;
        auto &program=pipeline->_s20Program;
        XcmTexture *tex=nil;
        unsigned sw=1,sh=1,filter=0;
        if (program.sampled) {
            tex=textures[program.texture];
            if (!usable(tex) || tex==target || tex->_handle==target->_handle ||
                (tex->_buffer && tex->_buffer==target->_buffer) ||
                (tex->_iosurface && target->_iosurface &&
                 IOSurfaceGetID(tex->_iosurface)==IOSurfaceGetID(target->_iosurface))) return false;
            sw=unsigned(tex->_width); sh=unsigned(tex->_height);
            if (program.sampler==31) filter=6;
            else {
                auto *sam=samplers[program.sampler];
                if (![sam isKindOfClass:XcmSampler.class] || !sam->_s20Filter) return false;
                filter=sam->_s20Filter;
            }
        }
        float data[116]{};
        for (unsigned i=0;i<4;i++) for (unsigned c=0;c<4;c++) {
            auto r=program.matrix[i][c];
            if (r.kind && !read(r,false,0,data[i*4+c])) return false;
        }
        data[16]=vp.width/2880.; data[17]=vp.height/1920.;
        data[18]=(2*vp.originX+vp.width)/2880.-1;data[19]=1-(2*vp.originY+vp.height)/1920.;
        data[20]=clip.x;data[21]=clip.y;data[22]=clip.x+clip.width;data[23]=clip.y+clip.height;
        data[24]=sw;data[25]=sh;data[26]=filter&3;
        data[27]=tex && tex->_pixelFormat==MTLPixelFormatRGBA8Unorm;
        data[112]=target->_pixelFormat==MTLPixelFormatRGBA8Unorm;
        for (unsigned i=0;i<6;i++) {
            constexpr unsigned strip[]={0,1,2,2,1,3};
            unsigned k=type==MTLPrimitiveTypeTriangleStrip ? strip[i]:i%count;
            if (count==3 && i>=3) k=2;  // degenerate second triangle
            unsigned id=unsigned(first)+k;
            if (idx) {
                unsigned bytes=indexType==MTLIndexTypeUInt16 ? 2:4;
                unsigned raw=0;
                if (offset%bytes || !Binding{idx,nil,offset}.read(k*bytes,&raw,bytes) ||
                    base+int64_t(raw)<0 || base+int64_t(raw)>0xffffffffLL ||
                    (type==MTLPrimitiveTypeTriangleStrip && raw==(bytes==2 ? 65535u:0xffffffffu))) return false;
                id=unsigned(base+int64_t(raw));
            }
            float *v=data+32+i*8;
            for (unsigned j=0;j<program.inputs;j++) if (!read(program.v[j],false,id,v[j])) return false;
            for (unsigned j=0;j<program.lanes;j++) if (!read(program.vary[j],false,id,v[4+j])) return false;
            if (filter&4) {v[4]/=sw; v[5]/=sh;}
        }
        for (unsigned j=0;j<program.steps;j++) {
            data[28+j]=1;
            for (unsigned c=0;c<4;c++) {
                auto m=program.mul[j][c],a=program.add[j][c];
                if (!read(m.kind ? m:air::number(1),true,0,data[80+8*j+c]) ||
                    !read(a.kind ? a:air::number(0),true,0,data[84+8*j+c])) return false;
            }
        }
        size_t texels=sw*sh;
        packet.resize(1024+texels+extent/4);
        memset(packet.data(),0,4096);memcpy(packet.data(),data,sizeof(data));
        if (tex && !textureRead(tex,packet.data()+1024,sw*4)) return false;
        memcpy(packet.data()+1024+texels,image.data(),extent);
        uint64_t input[]={target->_height,sw,sh,uint64_t(pipeline->_blendEnabled)};
        size_t received=extent;
        auto rc=IOConnectCallMethod(channel.load(),21,input,4,packet.data(),packet.size()*4,
                                    nullptr,nullptr,image.data(),&received);
        if (rc!=KERN_SUCCESS || received!=extent) {++airCounts[5];return false;}
        ++jobs;kinds|=idx ? (count==6 && type==MTLPrimitiveTypeTriangle ? 6:2):1;
        return true;
    }
    bool publish(XcmCommandBuffer *cb) {
        if (!jobs || !xm2v_texture_replace_region(target->_handle,0,0,0,target->_width,target->_height,
                                                  1,0,0,image.data(),pitch,extent)) return false;
        if (target->_iosurface) {
            [cb markDirtyIOSurfaceTexture:target];
            if (target->_width==2880 && target->_height==1920)
                encoded(cb,IOSurfaceGetID(target->_iosurface),kinds);
        }
        airCounts[6].fetch_add(jobs);
        return true;
    }
};
typedef bool (^Action)(Batch *,id<MTLRenderCommandEncoder>);
} // namespace surface20

// Save typed operations, not borrowed client pointers. Unsupported state
// immediately replays the prefix into XCM. A failed draw discards the entire
// unpublished batch and replays it once, in the original order.
@interface S20Layer : S20Render {
@public
    NSMutableArray *ops;
}
- (BOOL)execute;
@end
@implementation S20Layer
- (id<MTLRenderCommandEncoder>)legacy {
    if (!original && ops.count) {
        ++surface20::airCounts[7];
        BOOL end=ended;
        ended=NO;
        id<MTLRenderCommandEncoder> enc=[super legacy];
        for (surface20::Action action in ops) action(nullptr,enc);
        [ops removeAllObjects];
        if (end) [enc endEncoding];
        ended=end;
        return enc;
    }
    return [super legacy];
}
- (void)record:(surface20::Action)action {
    if (original || state || ended || ops.count>=256) action(nullptr,[self legacy]);
    else [ops addObject:[action copy]];
}
- (BOOL)execute {
    if (!ended || original || !surface20::candidate(pass)) return NO;
    surface20::Batch batch;
    if (!batch.setup(pass)) return NO;
    for (surface20::Action action in ops) if (!action(&batch,nil)) {
        ++surface20::airCounts[4];return NO;
    }
    return batch.publish(cb);
}
- (void)setRenderPipelineState:(id<MTLRenderPipelineState>)p {
    XcmRenderPipeline *r=(XcmRenderPipeline *)p;
    if (![r isKindOfClass:XcmRenderPipeline.class] || !r->_s20Eligible) {
        if (!ops.count && surface20::simple(pass)) [super setRenderPipelineState:p];
        else [[self legacy] setRenderPipelineState:p];
        return;
    }
    [self record:^bool(surface20::Batch *b,id<MTLRenderCommandEncoder> e) {
        if (b) b->pipeline=r;
        else [e setRenderPipelineState:p];
        return true;
    }];
}
#define S20_BIND(STAGE,FIELD) \
- (void)set##STAGE##Buffer:(id<MTLBuffer>)buf offset:(NSUInteger)off atIndex:(NSUInteger)i { \
    if (i>=31) {[[self legacy] set##STAGE##Buffer:buf offset:off atIndex:i];return;} \
    [self record:^bool(surface20::Batch *b,id<MTLRenderCommandEncoder> e) { \
        if (b) b->FIELD[i]={(XcmBuffer *)buf,nil,off}; \
        else [e set##STAGE##Buffer:buf offset:off atIndex:i];return true; \
    }]; \
} \
- (void)set##STAGE##Bytes:(const void *)v length:(NSUInteger)n atIndex:(NSUInteger)i { \
    if (!v || !n || n>4096 || i>=31) {[[self legacy] set##STAGE##Bytes:v length:n atIndex:i];return;} \
    NSData *data=[NSData dataWithBytes:v length:n]; \
    [self record:^bool(surface20::Batch *b,id<MTLRenderCommandEncoder> e) { \
        if (b) b->FIELD[i]={nil,data,0}; \
        else [e set##STAGE##Bytes:data.bytes length:data.length atIndex:i];return true; \
    }]; \
} \
- (void)set##STAGE##BufferOffset:(NSUInteger)off atIndex:(NSUInteger)i { \
    [self record:^bool(surface20::Batch *b,id<MTLRenderCommandEncoder> e) { \
        if (b) {if (i>=31 || !b->FIELD[i].buffer) return false;b->FIELD[i].offset=off;} \
        else [e set##STAGE##BufferOffset:off atIndex:i];return true; \
    }]; \
} \
- (void)set##STAGE##Buffers:(const id<MTLBuffer> *)buffers offsets:(const NSUInteger *)offsets withRange:(NSRange)range { \
    if (!buffers || !offsets || range.location>31 || range.length>31-range.location) { \
        [[self legacy] set##STAGE##Buffers:buffers offsets:offsets withRange:range];return; \
    } \
    for (NSUInteger k=0;k<range.length;k++) [self set##STAGE##Buffer:buffers[k] offset:offsets[k] atIndex:range.location+k]; \
}
S20_BIND(Vertex,vertex)
S20_BIND(Fragment,fragment)
#undef S20_BIND
- (void)setFragmentTexture:(id<MTLTexture>)t atIndex:(NSUInteger)i {
    [self record:^bool(surface20::Batch *b,id<MTLRenderCommandEncoder> e) {
        if (b) {if (i>=31) return false;b->textures[i]=(XcmTexture *)t;}
        else [e setFragmentTexture:t atIndex:i];return true;
    }];
}
- (void)setFragmentSamplerState:(id<MTLSamplerState>)s atIndex:(NSUInteger)i {
    [self record:^bool(surface20::Batch *b,id<MTLRenderCommandEncoder> e) {
        if (b) {if (i>=31) return false;b->samplers[i]=(XcmSampler *)s;}
        else [e setFragmentSamplerState:s atIndex:i];return true;
    }];
}
- (void)setFragmentTextures:(const id<MTLTexture> *)textures withRange:(NSRange)range {
    if (!textures || range.location>31 || range.length>31-range.location) {
        [[self legacy] setFragmentTextures:textures withRange:range];return;
    }
    for (NSUInteger i=0;i<range.length;i++) [self setFragmentTexture:textures[i] atIndex:range.location+i];
}
- (void)setFragmentSamplerStates:(const id<MTLSamplerState> *)samplers withRange:(NSRange)range {
    if (!samplers || range.location>31 || range.length>31-range.location) {
        [[self legacy] setFragmentSamplerStates:samplers withRange:range];return;
    }
    for (NSUInteger i=0;i<range.length;i++) [self setFragmentSamplerState:samplers[i] atIndex:range.location+i];
}
// Preserve explicitly set defaults for replay. Front-facing winding has
// no effect without culling or a front_facing input in the accepted AIR.
#define S20_STATE(SEL,TYPE,OK) \
- (void)SEL:(TYPE)value { \
    if (!(OK)) {[[self legacy] SEL:value];return;} \
    [self record:^bool(surface20::Batch *b,id<MTLRenderCommandEncoder> e) { \
        if (!b) [e SEL:value];return true; \
    }]; \
}
S20_STATE(setCullMode,MTLCullMode,value==MTLCullModeNone)
S20_STATE(setTriangleFillMode,MTLTriangleFillMode,value==MTLTriangleFillModeFill)
S20_STATE(setFrontFacingWinding,MTLWinding,value==MTLWindingClockwise || value==MTLWindingCounterClockwise)
S20_STATE(setDepthStencilState,id<MTLDepthStencilState>,!value)
#undef S20_STATE
- (void)setViewport:(MTLViewport)vp {
    [self record:^bool(surface20::Batch *b,id<MTLRenderCommandEncoder> e) {
        if (b) b->vp=vp;else [e setViewport:vp];return true;
    }];
}
- (void)setScissorRect:(MTLScissorRect)clip {
    [self record:^bool(surface20::Batch *b,id<MTLRenderCommandEncoder> e) {
        if (b) b->clip=clip;else [e setScissorRect:clip];return true;
    }];
}
- (void)drawPrimitives:(MTLPrimitiveType)t vertexStart:(NSUInteger)start vertexCount:(NSUInteger)n {
    if (state || !ops.count) {[super drawPrimitives:t vertexStart:start vertexCount:n];return;}
    [self drawPrimitives:t vertexStart:start vertexCount:n instanceCount:1 baseInstance:0];
}
- (void)drawPrimitives:(MTLPrimitiveType)t vertexStart:(NSUInteger)start vertexCount:(NSUInteger)n instanceCount:(NSUInteger)i {
    [self drawPrimitives:t vertexStart:start vertexCount:n instanceCount:i baseInstance:0];
}
- (void)drawPrimitives:(MTLPrimitiveType)t vertexStart:(NSUInteger)start vertexCount:(NSUInteger)n
          instanceCount:(NSUInteger)i baseInstance:(NSUInteger)b0 {
    [self record:^bool(surface20::Batch *b,id<MTLRenderCommandEncoder> e) {
        if (b) return i==1 && !b0 && b->draw(t,start,n,nil,MTLIndexTypeUInt16,0,0);
        [e drawPrimitives:t vertexStart:start vertexCount:n instanceCount:i baseInstance:b0];return true;
    }];
}
- (void)drawIndexedPrimitives:(MTLPrimitiveType)t indexCount:(NSUInteger)n indexType:(MTLIndexType)it
                  indexBuffer:(id<MTLBuffer>)ib indexBufferOffset:(NSUInteger)off {
    [self drawIndexedPrimitives:t indexCount:n indexType:it indexBuffer:ib indexBufferOffset:off instanceCount:1];
}
- (void)drawIndexedPrimitives:(MTLPrimitiveType)t indexCount:(NSUInteger)n indexType:(MTLIndexType)it
                  indexBuffer:(id<MTLBuffer>)ib indexBufferOffset:(NSUInteger)off instanceCount:(NSUInteger)i {
    [self drawIndexedPrimitives:t indexCount:n indexType:it indexBuffer:ib indexBufferOffset:off instanceCount:i baseVertex:0 baseInstance:0];
}
- (void)drawIndexedPrimitives:(MTLPrimitiveType)t indexCount:(NSUInteger)n indexType:(MTLIndexType)it
                  indexBuffer:(id<MTLBuffer>)ib indexBufferOffset:(NSUInteger)off instanceCount:(NSUInteger)i
                   baseVertex:(NSInteger)base baseInstance:(NSUInteger)b0 {
    [self record:^bool(surface20::Batch *b,id<MTLRenderCommandEncoder> e) {
        if (b) return i==1 && !b0 && ib && (it==MTLIndexTypeUInt16 || it==MTLIndexTypeUInt32) &&
            b->draw(t,0,n,(XcmBuffer *)ib,it,off,base);
        [e drawIndexedPrimitives:t indexCount:n indexType:it indexBuffer:ib indexBufferOffset:off
                   instanceCount:i baseVertex:base baseInstance:b0];return true;
    }];
}
@end
