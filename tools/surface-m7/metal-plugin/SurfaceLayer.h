// SPDX-License-Identifier: GPL-2.0-or-later
// XCM render adapter. All bindings are owned by the command buffer, and
// output stays in a private image until every draw of the pass has retired.
#pragma once
#include "SurfaceLibrary.h"
namespace surface23 {
static const air::Reader *llvmReader=nullptr;
static void loadReader(const char *path) {
    // Resolve only inside the companion XCM bundle already opened by XCM.
    if (!path || !*path) return;
    void *h=dlopen(path,RTLD_LOCAL|RTLD_LAZY|RTLD_NOLOAD);
    if (!h) return;
    static dispatch_once_t once;
    dispatch_once(&once,^{
        static air::Reader api(h);
        if (api.ready) llvmReader=&api;
    });
    dlclose(h);
}
static air::Flags flags(XcmFunction *fn) {
    air::Flags out;
    if (!fn->_constantValues) return out;
    std::vector<Xm2vConstant> values;
    std::deque<std::string> names;
    std::deque<std::vector<uint8_t>> bytes;
    xcmExtractConstants(fn->_constantValues,values,names,bytes);
    for (auto &v:values) {
        if (v.data_type!=MTLDataTypeBool || v.length!=1 || !v.bytes ||
            (v.name && !*v.name) || *((const uint8_t *)v.bytes)>1) return {};
        out.push_back({v.index,v.name ?: "",*((const uint8_t *)v.bytes)!=0});
    }
    return out;
}
// R8 and RG8 are a lossless projection of the first one or two RGBA
// lanes. The four existing blend factors never consume destination alpha.
static unsigned narrow(MTLPixelFormat f) {
    return f==MTLPixelFormatR8Unorm ? 1:f==MTLPixelFormatRG8Unorm ? 2:0;
}
static bool redFirst(MTLPixelFormat f) {
    return f==MTLPixelFormatRGBA8Unorm || narrow(f);
}
static bool lower(MTLRenderPipelineDescriptor *d,XcmRenderPipeline *state) {
    ++airCounts[0];
    auto fail=[](unsigned i) {++airCounts[i];return false;};
    auto *v=(XcmFunction *)d.vertexFunction,*f=(XcmFunction *)d.fragmentFunction;
    auto *rt=d.colorAttachments[0];
    auto reject=[&](unsigned i) {++airCounts[3];return fail(i);};
    if (!f) ++pipeCounts[NoFragment]; // stencil-only pipelines stay with XCM
    if (d.depthAttachmentPixelFormat || d.stencilAttachmentPixelFormat) ++pipeCounts[DepthFormat];
    for (unsigned i=1;i<8;i++) if (d.colorAttachments[i].pixelFormat) {
        ++pipeCounts[ExtraFormat];break;
    }
    if (!llvmReader) return reject(8);
    if (![v isKindOfClass:XcmFunction.class] || ![f isKindOfClass:XcmFunction.class]) return reject(9);
    if (d.rasterSampleCount!=1 || d.alphaToCoverageEnabled || d.alphaToOneEnabled ||
        !d.rasterizationEnabled) return reject(11);
    // Fixed state is per attachment. Pixel formats for depth/stencil
    // and unused colour slots do not imply stores. Check the actual pass
    // below and only allow a proven single RT0 AIR result.
    if (rt.writeMask!=MTLColorWriteMaskAll) ++pipeCounts[Masked];
    if (!rt.writeMask || (rt.writeMask & ~MTLColorWriteMaskAll)) return reject(13);
    bool rgba=redFirst(rt.pixelFormat);
    bool fp16=rt.pixelFormat==MTLPixelFormatRGBA16Float;
    if (fp16) ++pipeCounts[FloatTarget];
    if (rt.pixelFormat!=MTLPixelFormatBGRA8Unorm && !rgba && !fp16) {
        bool srgb=rt.pixelFormat==MTLPixelFormatBGRA8Unorm_sRGB || rt.pixelFormat==MTLPixelFormatRGBA8Unorm_sRGB;
        ++pipeCounts[srgb ? SRGB:OtherFormat];
        return reject(13);
    }
    unsigned mask=(rt.writeMask&MTLColorWriteMaskRed ? (rgba ? 0xff:0xff0000):0) |
                  (rt.writeMask&MTLColorWriteMaskGreen ? 0xff00:0) |
                  (rt.writeMask&MTLColorWriteMaskBlue ? (rgba ? 0xff0000:0xff):0) |
                  (rt.writeMask&MTLColorWriteMaskAlpha ? 0xff000000u:0);
    if (rt.blendingEnabled && (rt.rgbBlendOperation!=MTLBlendOperationAdd ||
        rt.alphaBlendOperation!=MTLBlendOperationAdd || rt.sourceRGBBlendFactor!=MTLBlendFactorOne ||
        rt.sourceAlphaBlendFactor!=MTLBlendFactorOne ||
        rt.destinationRGBBlendFactor!=MTLBlendFactorOneMinusSourceAlpha ||
        rt.destinationAlphaBlendFactor!=MTLBlendFactorOneMinusSourceAlpha)) return reject(14);
    state->_s23Write=fp16 ? unsigned(rt.writeMask):mask;
    auto &plan=state->_s23Program;
    auto &reader=*const_cast<air::Reader *>(llvmReader);
    air::Module vertex(reader),fragment(reader);
    for (unsigned i=0;i<2;i++) {
        auto stage=[&](unsigned reason) {++airCounts[1+i];return fail(16+3*i+reason);};
        XcmFunction *fn=i ? f:v;
        __attribute__((objc_precise_lifetime)) NSData *lib=fn->_library ? fn->_library->_metallibData:nil;
        NSString *name=fn->_sourceName ?: fn->_name;
        const char *entry=name.UTF8String;
        if (!entry || strlen(entry)!=[name lengthOfBytesUsingEncoding:NSUTF8StringEncoding]) {
            ++routeCounts[NoData];return stage(0);
        }
        // Keep the NSData owner alive through the bounded LLVM copy.
        library::Span bc{};
        library::Status container;
        auto status=library::extract({(const uint8_t *)lib.bytes,lib.length},entry,i,bc,container);
        static_assert(unsigned(library::Bitcode)==unsigned(BadBC));
        if (container<=library::Wrapped) ++routeCounts[container];
        if (status>library::Wrapped) {++routeCounts[status];return stage(0);}
        ++routeCounts[i ? FS:VS];
        auto &module=i ? fragment:vertex;
        if (!module.parse((const char *)bc.p,bc.n,entry,!i,flags(fn))) {
            if (module.missingFlag) return reject(10);
            return stage(1);
        }
    }
    unsigned channels=narrow(rt.pixelFormat);
    if (!vertex.vertex(plan,&fragment)) {++airCounts[1];return fail(18);}
    if (!fragment.fragment(plan,channels && !rt.blendingEnabled ? channels:4)) {
        ++airCounts[2];return fail(21);
    }
    if (vertex.specialized || fragment.specialized) ++airCounts[25];
    if (fp16) ++routeCounts[HalfPS];
    if (narrow(rt.pixelFormat)) ++routeCounts[NarrowPS];
    ++airCounts[24];
    state->_s23Layout=[d.vertexDescriptor copy];
    state->_s23Format=rt.pixelFormat;
    return true;
}
static bool usable(XcmTexture *t,bool target=false) {
    if (![t isKindOfClass:XcmTexture.class] || !t->_handle || t->_iosurfacePlane ||
        t->_iosurfaceIsYCbCrBacking || !t->_width || !t->_height || t->_width>4096 || t->_height>4096 ||
        t->_width*t->_height>2880*1920 || t->_sampleCount!=1 || t->_textureType!=MTLTextureType2D ||
        t->_depth!=1 || t->_mipLevels!=1 || t->_arrayLength!=1 ||
        (t->_options&MTLResourceStorageModeMask)==MTLResourceStorageModeMemoryless ||
        (t->_pixelFormat!=MTLPixelFormatBGRA8Unorm && !redFirst(t->_pixelFormat) &&
         !(t->_pixelFormat==MTLPixelFormatRGBA16Float &&
           (target || t->_width*t->_height<=2880*960)))) return false;
    // Keep the XCM plane mapping and writer tracking. No reinterpretation
    // of an arbitrary compressed plane, multiplanar image or buffer view.
    if (t->_buffer || t->_iosurfaceInPlace) {
        IOSurfaceRef surface=t->_iosurface;
        if (!surface || !t->_iosurfaceInPlace || !t->_buffer || !t->_buffer->_handle ||
            IOSurfaceGetPlaneCount(surface)>1 || t->_width>IOSurfaceGetWidth(surface) ||
            t->_height>IOSurfaceGetHeight(surface)) return false;
        const size_t planes=IOSurfaceGetPlaneCount(surface);
        const uint32_t format=IOSurfaceGetPixelFormat(surface);
        const size_t row=planes ? IOSurfaceGetBytesPerRowOfPlane(surface,0):IOSurfaceGetBytesPerRow(surface);
        const size_t bpe=planes ? IOSurfaceGetBytesPerElementOfPlane(surface,0):IOSurfaceGetBytesPerElement(surface);
        if (t->_pixelFormat==MTLPixelFormatRGBA16Float) {
            // SnapMetal AdrenoCompressedSurfaceRow, restricted to a
            // single, exact linear XCM plane with room for all components.
            if (format==0x26526841) {
                if (t->_width!=IOSurfaceGetWidth(surface) || row!=((8*t->_width+63)&~size_t(63)) ||
                    (bpe!=1 && bpe!=8)) return false;
            } else if (format!=0x52476841 || bpe!=8 || row<8*t->_width) return false;
            if (row>IOSurfaceGetAllocSize(surface)/t->_height) return false;
        } else if (t->_pixelFormat!=MTLPixelFormatBGRA8Unorm) return false;
        else if (format==0x26424741) {
            if (t->_width!=2880 || t->_height!=1920 ||
                storeLayout(true,false,format,planes,row,bpe,IOSurfaceGetAllocSize(surface))!=2) return false;
        } else if (format!=0x42475241 || bpe!=4 || row<t->_width*4 ||
                   row>IOSurfaceGetAllocSize(surface)/t->_height) return false;
    }
    auto s=t->_swizzle;
    return s.red==MTLTextureSwizzleRed && s.green==MTLTextureSwizzleGreen &&
        s.blue==MTLTextureSwizzleBlue && s.alpha==MTLTextureSwizzleAlpha;
}
// No side effect is observable when an unused attachment is discarded
// or simply preserved. Resolve actions, aliases and stored clears always
// require the original encoder. A real depth/stencil test also forces replay.
static bool passive(MTLRenderPassAttachmentDescriptor *a,XcmTexture *target) {
    if (a.resolveTexture || a.storeActionOptions) return false;
    if (!a.texture) return true;
    auto *t=(XcmTexture *)a.texture;
    if (![t isKindOfClass:XcmTexture.class] || !t->_handle || t==target ||
        t->_handle==target->_handle || t->_buffer || t->_iosurface ||
        t->_width!=target->_width || t->_height!=target->_height || t->_sampleCount!=1 ||
        t->_textureType!=MTLTextureType2D || a.slice || a.level || a.depthPlane) return false;
    return a.storeAction==MTLStoreActionDontCare ||
           (a.storeAction==MTLStoreActionStore && a.loadAction==MTLLoadActionLoad);
}
static bool candidate(MTLRenderPassDescriptor *p) {
    if (!active.load() || !p) return false;
    auto *a=p.colorAttachments[0];
    auto *t=(XcmTexture *)a.texture;
    if (!usable(t,true) || t->_width>2880 || t->_height>1920) return refused(BadTarget);
    if (a.resolveTexture || a.level || a.slice ||
        a.depthPlane || a.storeActionOptions || a.storeAction!=MTLStoreActionStore ||
        (a.loadAction!=MTLLoadActionClear && a.loadAction!=MTLLoadActionLoad &&
         a.loadAction!=MTLLoadActionDontCare) ||
        p.visibilityResultBuffer || p.renderTargetArrayLength>1 ||
        (p.renderTargetWidth && p.renderTargetWidth!=t->_width) ||
        (p.renderTargetHeight && p.renderTargetHeight!=t->_height) ||
        p.rasterizationRateMap || p.tileWidth || p.tileHeight || p.imageblockSampleLength ||
        p.threadgroupMemoryLength || [p getSamplePositions:nullptr count:0]) return false;
    if (!passive(p.depthAttachment,t) || !passive(p.stencilAttachment,t)) {
        ++pipeCounts[DepthActive];return false;
    }
    for (unsigned i=1;i<8;i++) if (!passive(p.colorAttachments[i],t)) {
        ++pipeCounts[ExtraActive];return false;
    }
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
static bool textureRead(XcmTexture *t,unsigned *dst,size_t row) {
    if (t->_iosurface) [t syncFromIOSurfaceIfNeeded];
    if (!xm2v_texture_get_bytes(t->_handle,dst,row,row*t->_height,0,0,0,t->_width,t->_height,1,0,0)) return false;
    unsigned n=narrow(t->_pixelFormat);
    if (n) {
        // Expand backwards in the same row. Metal supplies zero for
        // missing G/B and one for missing alpha on a normalized texture.
        for (size_t y=0;y<t->_height;y++) {
            unsigned *d=dst+y*(row/4);
            const auto *in=(const unsigned char *)d;
            for (size_t x=t->_width;x--;) d[x]=0xff000000u|in[n*x]|(n==2 ? in[n*x+1]<<8:0);
        }
    }
    return true;
}
struct Batch {
    XcmRenderPipeline *pipeline=nil;
    XcmTexture *target=nil, *textures[31]{};
    XcmSampler *samplers[31]{};
    Binding vertex[31]{},fragment[31]{};
    MTLViewport vp{};
    MTLScissorRect clip{};
    size_t pitch=11520;
    bool fp16=false;
    size_t extent=0;
    unsigned jobs=0,kinds=0;
    std::vector<unsigned> image,packet;
    bool setup(MTLRenderPassDescriptor *pass) {
        auto *a=pass.colorAttachments[0];
        target=(XcmTexture *)a.texture;
        vp={0,0,double(target->_width),double(target->_height),0,1};
        clip={0,0,target->_width,target->_height};
        fp16=target->_pixelFormat==MTLPixelFormatRGBA16Float;
        pitch=fp16 ? 23040:11520;
        extent=pitch*target->_height;
        uint32_t word=0;unsigned bytes=0;
        if (a.loadAction==MTLLoadActionClear && !fp16 &&
            !clearWord(a,target->_pixelFormat,word,bytes)) return false;
        image.assign(extent/4,word);
        if (fp16 && a.loadAction==MTLLoadActionClear) {
            auto c=a.clearColor;
            double values[]={c.red,c.green,c.blue,c.alpha};
            _Float16 pixel[4];
            for (unsigned i=0;i<4;i++) {
                if (!std::isfinite(values[i]) || std::abs(values[i])>65504) return false;
                pixel[i]=(_Float16)values[i];
            }
            for (size_t i=0;i<image.size();i+=2) memcpy(image.data()+i,pixel,8);
        }
        if (a.loadAction==MTLLoadActionLoad) ++pipeCounts[Loaded];
        return a.loadAction!=MTLLoadActionLoad || textureRead(target,image.data(),pitch);
    }
    bool read(air::Ref r,bool fs,unsigned index,float &value) const {
        if (r.kind==air::Number) {value=r.number;return true;}
        if (r.slot>=31) return false;
        size_t off=r.offset,slot=r.slot,stride=r.stride;
        unsigned bytes=4;
        if (r.kind==air::Attr && !fs) {
            auto *a=pipeline->_s23Layout.attributes[slot];
            if (!a || a.bufferIndex>=31 || a.offset>65535 || off%4) return refused(BadAttr);
            unsigned lane=off/4,components=0;
            if (a.format>=MTLVertexFormatFloat && a.format<=MTLVertexFormatFloat4)
                components=1+a.format-MTLVertexFormatFloat;
            else if (a.format>=MTLVertexFormatHalf2 && a.format<=MTLVertexFormatHalf4) {
                components=2+a.format-MTLVertexFormatHalf2;bytes=2;
            } else if (a.format>=MTLVertexFormatUChar2Normalized && a.format<=MTLVertexFormatUChar4Normalized) {
                components=2+a.format-MTLVertexFormatUChar2Normalized;bytes=1;
            } else if (a.format==MTLVertexFormatUChar4Normalized_BGRA) {
                components=4;bytes=1;if (lane==0 || lane==2) lane=2-lane;
            }
            if (!components || lane>3) return refused(BadAttr);
            auto *layout=pipeline->_s23Layout.layouts[a.bufferIndex];
            if (layout.stepFunction!=MTLVertexStepFunctionPerVertex || layout.stepRate!=1 ||
                !layout.stride || layout.stride>65536 ||
                a.offset+components*bytes>layout.stride) return refused(BadAttr);
            if (lane>=components) {value=lane==3 ? 1:0;return true;}
            off=a.offset+lane*bytes;stride=layout.stride;slot=a.bufferIndex;
        } else if (r.kind!=air::Buffer) return false;
        auto &binding=(fs ? fragment:vertex)[slot];
        unsigned char raw[4]{};
        if ((target->_buffer && binding.buffer==target->_buffer) ||
            !binding.read(off+index*stride,raw,bytes)) return false;
        if (bytes==1) value=raw[0]*(1.0f/255.0f);
        else if (bytes==2) {_Float16 h;memcpy(&h,raw,2);value=h;}
        else memcpy(&value,raw,4);
        return std::isfinite(value);
    }
    bool draw(MTLPrimitiveType type,NSUInteger first,NSUInteger count,XcmBuffer *idx,
              MTLIndexType indexType,NSUInteger offset,NSInteger base) {
        // Split complete triangle lists into ordered groups. Keep the
        // accumulated image private until all groups have completed.
        if (type==MTLPrimitiveTypeTriangleStrip && count>4 && count<=66 &&
            first<=0xffffffffu-count && (!idx || offset<=SIZE_MAX-4*count)) {
            const size_t stride=indexType==MTLIndexTypeUInt16 ? 2:4;
            // Step by two to preserve winding and the shared edge.
            for (NSUInteger i=0;i+2<count;i+=2)
                if (!group(type,idx ? first:first+i,std::min<NSUInteger>(4,count-i),idx,
                           indexType,idx ? offset+i*stride:offset,base)) {
                    ++airCounts[30];return false;
                }
            ++airCounts[26];return true;
        }
        if (type==MTLPrimitiveTypeTriangle && count>6 && count%3==0 &&
            count<=6*(32-jobs) && first<=0xffffffffu-count &&
            (!idx || offset<=SIZE_MAX-4*count)) {
            const size_t stride=indexType==MTLIndexTypeUInt16 ? 2:4;
            for (NSUInteger i=0;i<count;i+=6)
                if (!group(type,idx ? first:first+i,std::min<NSUInteger>(6,count-i),idx,
                           indexType,idx ? offset+i*stride:offset,base)) {
                    ++airCounts[30];return false;
                }
            ++airCounts[26];return true;
        }
        if (group(type,first,count,idx,indexType,offset,base)) return true;
        ++airCounts[30];return false;
    }
    bool group(MTLPrimitiveType type,NSUInteger first,NSUInteger count,XcmBuffer *idx,
               MTLIndexType indexType,NSUInteger offset,NSInteger base) {
        if (!pipeline || !pipeline->_s23Eligible || pipeline->_s23Format!=target->_pixelFormat ||
            (idx && idx==target->_buffer) ||
            (type!=MTLPrimitiveTypeTriangle && type!=MTLPrimitiveTypeTriangleStrip) ||
            (type==MTLPrimitiveTypeTriangle ? (count!=3 && count!=6):(count!=3 && count!=4)) || jobs>=32 ||
            first>0xffffffffu-6 || base<-0xffffffffLL || base>0xffffffffLL) return refused(BadShape);
        if (clip.x>=target->_width || clip.y>=target->_height || !clip.width || !clip.height ||
            clip.width>target->_width-clip.x || clip.height>target->_height-clip.y ||
            vp.znear!=0 || vp.zfar!=1 || !(vp.originX>=0 && vp.originY>=0 && vp.width>0 && vp.height>0 &&
            vp.width+vp.originX<=target->_width && vp.height+vp.originY<=target->_height)) return refused(BadView);
        auto &program=pipeline->_s23Program;
        XcmTexture *tex=nil;
        unsigned sw=1,sh=1,filter=0;
        if (program.sampled) {
            tex=textures[program.texture];
            if (!usable(tex) || tex==target || tex->_handle==target->_handle ||
                (tex->_buffer && tex->_buffer==target->_buffer) ||
                (tex->_iosurface && target->_iosurface &&
                 IOSurfaceGetID(tex->_iosurface)==IOSurfaceGetID(target->_iosurface))) return refused(Texture);
            sw=unsigned(tex->_width); sh=unsigned(tex->_height);
            if (program.sampler==31) filter=6;
            else {
                auto *sam=samplers[program.sampler];
                if (![sam isKindOfClass:XcmSampler.class] || !sam->_s23Filter) return refused(Sampler);
                filter=sam->_s23Filter;
            }
        }
        const bool wide=tex && tex->_pixelFormat==MTLPixelFormatRGBA16Float;
        if (wide && program.requiresUnorm) return refused(Texture);
        float data[116]{};
        for (unsigned i=0;i<4;i++) for (unsigned c=0;c<4;c++) {
            auto r=program.matrix[i][c];
            if (r.kind && !read(r,false,0,data[i*4+c])) return refused(Matrix);
        }
        data[16]=vp.width/2880.;
        data[18]=(2*vp.originX+vp.width)/2880.-1;
        data[20]=clip.x;data[22]=clip.x+clip.width;
        data[24]=sw;data[25]=sh;data[26]=filter&3;
        data[27]=wide ? 2:(tex && redFirst(tex->_pixelFormat));
        data[112]=redFirst(target->_pixelFormat);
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
                    (type==MTLPrimitiveTypeTriangleStrip && raw==(bytes==2 ? 65535u:0xffffffffu))) return refused(Indices);
                id=unsigned(base+int64_t(raw));
            }
            float *v=data+32+i*8;
            for (unsigned j=0;j<program.inputs;j++) if (!read(program.v[j],false,id,v[j])) return refused(Vertex);
            for (unsigned j=0;j<program.lanes;j++) if (!read(program.vary[j],false,id,v[4+j])) return refused(Vertex);
            if (filter&4) {v[4]/=sw; v[5]/=sh;}
        }
        for (unsigned j=0;j<program.steps;j++) {
            data[28+j]=1;
            for (unsigned c=0;c<4;c++) {
                auto m=program.mul[j][c],a=program.add[j][c];
                if (!read(m.kind ? m:air::number(1),true,0,data[80+8*j+c]) ||
                    !read(a.kind ? a:air::number(0),true,0,data[84+8*j+c])) return refused(Fragment);
            }
        }
        // A submission never exceeds the private 22 MiB staging window.
        // FP16 keeps full precision. Shift the viewport and intersect the
        // scissor independently for each 960-row render target. No band
        // becomes visible before the last fence of the entire pass.
        const size_t rows=fp16 ? 960:1920,texels=sw*sh*(wide ? 2:1);
        packet.resize(1024+texels+pitch*std::min(rows,size_t(target->_height))/4);
        memset(packet.data(),0,4096);
        if (tex && !textureRead(tex,packet.data()+1024,sw*(wide ? 8:4))) return refused(Readback);
        const size_t bottom=clip.y+clip.height;
        for (size_t top=0;top<target->_height;top+=rows) {
            size_t h=std::min<size_t>(rows,target->_height-top);
            if (top>=bottom || top+h<=clip.y) continue;
            if (jobs>=32) return refused(BadShape);
            data[17]=vp.height/rows;
            data[19]=1-(2*(vp.originY-double(top))+vp.height)/rows;
            data[21]=std::max<size_t>(clip.y,top)-top;
            data[23]=std::min(bottom-top,h);
            size_t bytes=pitch*h;
            packet.resize(1024+texels+bytes/4);
            memcpy(packet.data(),data,sizeof(data));
            auto *before=packet.data()+1024+texels,*result=image.data()+top*(pitch/4);
            memcpy(before,result,bytes);
            uint64_t input[]={bytes/11520,sw,sh,uint64_t((wide ? 4:0)|(fp16 ? 2:0)|(pipeline->_blendEnabled ? 1:0))};
            size_t received=bytes;
            auto rc=IOConnectCallMethod(channel.load(),21,input,4,packet.data(),packet.size()*4,
                                        nullptr,nullptr,result,&received);
            if (rc!=KERN_SUCCESS || received!=bytes) {++airCounts[5];return false;}
            unsigned mask=pipeline->_s23Write;
            if (fp16 && mask!=MTLColorWriteMaskAll) {
                unsigned lo=((mask&MTLColorWriteMaskRed) ? 65535:0)|((mask&MTLColorWriteMaskGreen) ? 0xffff0000u:0);
                unsigned hi=((mask&MTLColorWriteMaskBlue) ? 65535:0)|((mask&MTLColorWriteMaskAlpha) ? 0xffff0000u:0);
                for (size_t i=0;i<bytes/4;i+=2) {
                    result[i]=(result[i]&lo)|(before[i]&~lo);
                    result[i+1]=(result[i+1]&hi)|(before[i+1]&~hi);
                }
                ++pipeCounts[Partial];
            } else if (!fp16 && mask!=~0u) {
                for (size_t i=0;i<bytes/4;i++) result[i]=(result[i]&mask)|(before[i]&~mask);
                ++pipeCounts[Partial];
            }
            if (wide) ++routeCounts[Source];
            ++jobs;
        }
        kinds|=idx ? (count==6 && type==MTLPrimitiveTypeTriangle ? 6:2):1;
        return true;
    }
    bool publish(XcmCommandBuffer *cb) {
        if (!jobs) return false;
        if (unsigned n=narrow(target->_pixelFormat)) {
            for (size_t y=0;y<target->_height;y++) {
                auto *row=image.data()+y*(pitch/4);
                for (size_t x=0;x<target->_width;x++) {
                    unsigned pixel=row[x];
                    memcpy((unsigned char *)row+x*n,&pixel,n);
                }
            }
            ++routeCounts[Packed8];
        }
        if (!xm2v_texture_replace_region(target->_handle,0,0,0,target->_width,target->_height,
                                                  1,0,0,image.data(),pitch,extent)) return false;
        if (target->_iosurface) {
            [cb markDirtyIOSurfaceTexture:target];
            if (target->_width==2880 && target->_height==1920 && target->_pixelFormat==MTLPixelFormatBGRA8Unorm)
                encoded(cb,IOSurfaceGetID(target->_iosurface),kinds);
        }
        airCounts[6].fetch_add(jobs);
        return true;
    }
};
typedef bool (^Action)(Batch *,id<MTLRenderCommandEncoder>);
} // namespace surface23

// Save typed operations, not borrowed client pointers. Unsupported state
// immediately replays the prefix into XCM. A failed draw discards the entire
// unpublished batch and replays it once, in the original order.
@interface S23Layer : S23Render {
@public
    NSMutableArray *ops;
}
- (BOOL)execute;
@end
@implementation S23Layer
- (id<MTLRenderCommandEncoder>)legacy {
    if (!original && ops.count) {
        ++surface23::airCounts[7];
        BOOL end=ended;
        ended=NO;
        id<MTLRenderCommandEncoder> enc=[super legacy];
        for (surface23::Action action in ops) action(nullptr,enc);
        [ops removeAllObjects];
        if (end) [enc endEncoding];
        ended=end;
        return enc;
    }
    return [super legacy];
}
- (void)record:(surface23::Action)action {
    if (original || state || ended || ops.count>=256) action(nullptr,[self legacy]);
    else [ops addObject:[action copy]];
}
- (BOOL)execute {
    if (!ended || original || !surface23::candidate(pass)) {++surface23::airCounts[27];return NO;}
    surface23::Batch batch;
    if (!batch.setup(pass)) {++surface23::airCounts[22];return NO;}
    for (surface23::Action action in ops) if (!action(&batch,nil)) {
        ++surface23::airCounts[4];return NO;
    }
    if (!batch.publish(cb)) {++surface23::airCounts[23];return NO;}
    return YES;
}
- (void)setRenderPipelineState:(id<MTLRenderPipelineState>)p {
    XcmRenderPipeline *r=(XcmRenderPipeline *)p;
    if (![r isKindOfClass:XcmRenderPipeline.class] || !r->_s23Eligible) {
        ++surface23::airCounts[29];
        if (!ops.count && surface23::simple(pass)) [super setRenderPipelineState:p];
        else [[self legacy] setRenderPipelineState:p];
        return;
    }
    [self record:^bool(surface23::Batch *b,id<MTLRenderCommandEncoder> e) {
        if (b) b->pipeline=r;
        else [e setRenderPipelineState:p];
        return true;
    }];
}
#define S23_BIND(STAGE,FIELD) \
- (void)set##STAGE##Buffer:(id<MTLBuffer>)buf offset:(NSUInteger)off atIndex:(NSUInteger)i { \
    if (i>=31) {[[self legacy] set##STAGE##Buffer:buf offset:off atIndex:i];return;} \
    [self record:^bool(surface23::Batch *b,id<MTLRenderCommandEncoder> e) { \
        if (b) b->FIELD[i]={(XcmBuffer *)buf,nil,off}; \
        else [e set##STAGE##Buffer:buf offset:off atIndex:i];return true; \
    }]; \
} \
- (void)set##STAGE##Bytes:(const void *)v length:(NSUInteger)n atIndex:(NSUInteger)i { \
    if (!v || !n || n>4096 || i>=31) {[[self legacy] set##STAGE##Bytes:v length:n atIndex:i];return;} \
    NSData *data=[NSData dataWithBytes:v length:n]; \
    [self record:^bool(surface23::Batch *b,id<MTLRenderCommandEncoder> e) { \
        if (b) b->FIELD[i]={nil,data,0}; \
        else [e set##STAGE##Bytes:data.bytes length:data.length atIndex:i];return true; \
    }]; \
} \
- (void)set##STAGE##BufferOffset:(NSUInteger)off atIndex:(NSUInteger)i { \
    [self record:^bool(surface23::Batch *b,id<MTLRenderCommandEncoder> e) { \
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
S23_BIND(Vertex,vertex)
S23_BIND(Fragment,fragment)
#undef S23_BIND
- (void)setFragmentTexture:(id<MTLTexture>)t atIndex:(NSUInteger)i {
    [self record:^bool(surface23::Batch *b,id<MTLRenderCommandEncoder> e) {
        if (b) {if (i>=31) return false;b->textures[i]=(XcmTexture *)t;}
        else [e setFragmentTexture:t atIndex:i];return true;
    }];
}
- (void)setFragmentSamplerState:(id<MTLSamplerState>)s atIndex:(NSUInteger)i {
    [self record:^bool(surface23::Batch *b,id<MTLRenderCommandEncoder> e) {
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
#define S23_STATE(SEL,TYPE,OK) \
- (void)SEL:(TYPE)value { \
    if (!(OK)) {[[self legacy] SEL:value];return;} \
    [self record:^bool(surface23::Batch *b,id<MTLRenderCommandEncoder> e) { \
        if (!b) [e SEL:value];return true; \
    }]; \
}
S23_STATE(setCullMode,MTLCullMode,value==MTLCullModeNone)
S23_STATE(setTriangleFillMode,MTLTriangleFillMode,value==MTLTriangleFillModeFill)
S23_STATE(setFrontFacingWinding,MTLWinding,value==MTLWindingClockwise || value==MTLWindingCounterClockwise)
S23_STATE(setStencilReferenceValue,uint32_t,true)
#undef S23_STATE
- (void)setDepthStencilState:(id<MTLDepthStencilState>)value {
    XcmDepthStencil *ds=(XcmDepthStencil *)value;
    if (ds && (![ds isKindOfClass:XcmDepthStencil.class] || !ds->_s23Neutral)) {
        ++surface23::pipeCounts[surface23::DepthActive];
        [[self legacy] setDepthStencilState:value];return;
    }
    [self record:^bool(surface23::Batch *b,id<MTLRenderCommandEncoder> e) {
        if (!b) [e setDepthStencilState:value];
        return true;
    }];
}
- (void)setViewport:(MTLViewport)vp {
    [self record:^bool(surface23::Batch *b,id<MTLRenderCommandEncoder> e) {
        if (b) b->vp=vp;else [e setViewport:vp];return true;
    }];
}
- (void)setScissorRect:(MTLScissorRect)clip {
    [self record:^bool(surface23::Batch *b,id<MTLRenderCommandEncoder> e) {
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
    [self record:^bool(surface23::Batch *b,id<MTLRenderCommandEncoder> e) {
        if (b && (i!=1 || b0)) return surface23::refused(surface23::Instance);
        if (b) return b->draw(t,start,n,nil,MTLIndexTypeUInt16,0,0);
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
    [self record:^bool(surface23::Batch *b,id<MTLRenderCommandEncoder> e) {
        if (b && (i!=1 || b0)) return surface23::refused(surface23::Instance);
        if (b) return ib && (it==MTLIndexTypeUInt16 || it==MTLIndexTypeUInt32) &&
            b->draw(t,0,n,(XcmBuffer *)ib,it,off,base);
        [e drawIndexedPrimitives:t indexCount:n indexType:it indexBuffer:ib indexBufferOffset:off
                   instanceCount:i baseVertex:base baseInstance:b0];return true;
    }];
}
@end
