// SPDX-License-Identifier: GPL-2.0-or-later
// XCM render adapter. All bindings are owned by the command buffer, and
// output stays in a private image until every draw of the pass has retired.
#pragma once
#include "SurfaceLibrary.h"
static Xm2vDevice *xcmDeviceHandle();
namespace surface29 {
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
    // The XCM representation is tightly packed (including three-lane
    // values). Match the Metal type as well as the size, even for bool/i8.
    struct Type {unsigned first,bits;const char *name;};
    static constexpr Type types[]={
        {MTLDataTypeBool,8,"bool"},{MTLDataTypeChar,8,"char"},{MTLDataTypeUChar,8,"uchar"},
        {MTLDataTypeShort,16,"short"},{MTLDataTypeUShort,16,"ushort"},
        {MTLDataTypeInt,32,"int"},{MTLDataTypeUInt,32,"uint"},
        {MTLDataTypeFloat,32,"float"},{MTLDataTypeHalf,16,"half"}
    };
    for (auto &v:values) {
        if (!v.bytes || (v.name && !*v.name) || out.size()>=256) return {};
        air::Flag f{v.index,v.name ?: "",{},"invalid"};
        for (auto &t:types) if (v.data_type>=t.first && v.data_type<t.first+4) {
            f.bits=t.bits; f.lanes=1+v.data_type-t.first;
            const unsigned n=f.bits/8;
            if (v.length!=n*f.lanes) break;
            f.type=t.name;
            for (unsigned i=0;i<f.lanes;i++) memcpy(&f.data[i],(const uint8_t *)v.bytes+i*n,n);
            break;
        }
        out.push_back(f);
    }
    return out;
}
// R8 and RG8 are a lossless projection of the first one or two RGBA
// lanes. The four existing blend factors never consume destination alpha.
static unsigned narrow(MTLPixelFormat f) {
    return f==MTLPixelFormatR8Unorm ? 1:f==MTLPixelFormatRG8Unorm ? 2:0;
}
// SnapMetal's format classes, with the actual X2 packet restriction:
// the reviewed IBs accept BGRA8 and linear RGBA16F. Convert at the
// boundaries only. Never change the layout of the live IOSurface.
static unsigned halfChannels(MTLPixelFormat f) {
    return f==MTLPixelFormatR16Float ? 1:f==MTLPixelFormatRG16Float ? 2:
           f==MTLPixelFormatRGBA16Float ? 4:0;
}
static bool gamma8(MTLPixelFormat f) {
    return f==MTLPixelFormatRGBA8Unorm_sRGB || f==MTLPixelFormatBGRA8Unorm_sRGB;
}
static bool packed10(MTLPixelFormat f) {
    return f==MTLPixelFormatRGB10A2Unorm || f==MTLPixelFormatBGR10A2Unorm;
}
static bool wideFormat(MTLPixelFormat f) {
    return halfChannels(f) || gamma8(f) || packed10(f);
}
struct TransferCurve {
    _Float16 linear[256]{};
    uint8_t encoded[0x3c01]{};
    TransferCurve() {
        // IEC sRGB transfer function. Alpha is always linear. Cache all
        // positive binary16 values in [0,1] instead of pow per channel.
        for (unsigned i=0;i<256;i++) {
            double x=i/255.;
            linear[i]=_Float16(x<=.04045 ? x/12.92:std::pow((x+.055)/1.055,2.4));
        }
        for (uint16_t i=0;i<=0x3c00;i++) {
            _Float16 v;memcpy(&v,&i,2);
            double x=v;
            encoded[i]=uint8_t(std::round(255*(x<=.0031308 ? x*12.92:1.055*std::pow(x,1/2.4)-.055)));
        }
    }
};
static const TransferCurve &curve() {static const TransferCurve c;return c;}
static void expandWide(MTLPixelFormat fmt,uint8_t *row,size_t width) {
    unsigned lanes=halfChannels(fmt);
    bool swap=fmt==MTLPixelFormatBGR10A2Unorm || fmt==MTLPixelFormatBGRA8Unorm_sRGB;
    for (size_t x=width;x--;) {
        _Float16 p[4]={0,0,0,1};
        if (lanes) memcpy(p,row+2*lanes*x,2*lanes);
        else {
            uint32_t word;memcpy(&word,row+4*x,4);
            for (unsigned c=0;c<3;c++) {
                unsigned i=swap ? 2-c:c;
                p[c]=gamma8(fmt) ? curve().linear[(word>>(8*i))&255]:
                     _Float16(float((word>>(10*i))&1023)/1023.f);
            }
            p[3]=gamma8(fmt) ? _Float16((word>>24)/255.f):_Float16((word>>30)/3.f);
        }
        memcpy(row+8*x,p,8);
    }
}
static bool packWide(MTLPixelFormat fmt,uint8_t *row,size_t width) {
    unsigned lanes=halfChannels(fmt);
    bool swap=fmt==MTLPixelFormatBGR10A2Unorm || fmt==MTLPixelFormatBGRA8Unorm_sRGB;
    for (size_t x=0;x<width;x++) {
        _Float16 p[4];memcpy(p,row+8*x,8);
        if (lanes) {memcpy(row+2*lanes*x,p,2*lanes);continue;}
        uint32_t word=0;
        for (unsigned c=0;c<4;c++) {
            if (!std::isfinite(float(p[c]))) return false;
            float v=std::clamp(float(p[c]),0.f,1.f);
            unsigned i=swap && c<3 ? 2-c:c;
            if (gamma8(fmt) && c<3) {
                uint16_t j=0;
                if (v>0) {auto h=_Float16(v);memcpy(&j,&h,2);}
                word|=unsigned(curve().encoded[j])<<(8*i);
            } else {
                unsigned max=gamma8(fmt) ? 255:c==3 ? 3:1023;
                word|=unsigned(std::nearbyint(v*max))<<((gamma8(fmt) ? 8:10)*i);
            }
        }
        memcpy(row+4*x,&word,4);
    }
    return true;
}
static bool redFirst(MTLPixelFormat f) {
    return f==MTLPixelFormatRGBA8Unorm || narrow(f);
}
static bool lower(MTLRenderPipelineDescriptor *d,XcmRenderPipeline *state) {
    ++airCounts[0];
    auto fail=[&](unsigned i) {state->_s30Reject|=i;++airCounts[i];return false;};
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
    // Keep only a small, public family code and a conversion stage.
    // Never upload names, hashes or data from the library.
    NSString *family=f->_sourceName ?: f->_name;
    state->_s30Reject=([family hasPrefix:@"UberComposite"] ? 1u:
        [family hasPrefix:@"SimpleTexture"] ? 2u:[family hasPrefix:@"AlphaTexture"] ? 3u:
        [family containsString:@"Shadow"] ? 4u:[family containsString:@"Blur"] ? 5u:
        [family containsString:@"Composite"] ? 6u:[family hasPrefix:@"SimpleColor"] ? 7u:8u)<<8;
    // Presence counts only. Names are never used to select code or
    // grant eligibility, and no user function names enter the journal.
    if ([f->_name isEqual:@"AlphaTextureFragment"]) audit(Audit::Alpha);
    if ([f->_name isEqual:@"SimpleTextureScaleToSDRFragment"]) audit(Audit::FloatSDR);
    if ([f->_name isEqual:@"ShadowCompositeFragment"]) audit(Audit::Shadow);
    if ([f->_name isEqual:@"BlurComposite"]) audit(Audit::Blur);
    if (d.rasterSampleCount!=1 || d.alphaToCoverageEnabled || d.alphaToOneEnabled ||
        !d.rasterizationEnabled) return reject(11);
    // Fixed state is per attachment. Pixel formats for depth/stencil
    // and unused colour slots do not imply stores. Check the actual pass
    // below and require plans for all live color outputs.
    if (rt.writeMask!=MTLColorWriteMaskAll) {++pipeCounts[Masked];countPass(PassStat::Mask);}
    if (!rt.writeMask) {++diagCounts[ZeroMask];countPass(PassStat::Zero);}
    if (rt.writeMask & ~MTLColorWriteMaskAll) return reject(13);
    bool rgba=redFirst(rt.pixelFormat);
    bool fp16=wideFormat(rt.pixelFormat);
    if (halfChannels(rt.pixelFormat)) {
        ++pipeCounts[FloatTarget];
        if (halfChannels(rt.pixelFormat)<4) ++diagCounts[HalfRG];
    }
    if (gamma8(rt.pixelFormat)) {++pipeCounts[SRGB];++diagCounts[Gamma];}
    if (packed10(rt.pixelFormat)) ++diagCounts[RGB10];
    if (rt.pixelFormat!=MTLPixelFormatBGRA8Unorm && !rgba && !fp16) {
        ++pipeCounts[OtherFormat];++diagCounts[OtherRT];
        if (rt.pixelFormat<256) mark(rt.pixelFormat/32,rt.pixelFormat%32);
        return reject(13);
    }
    // The fixed FP16 target does not quantize after each blend. Do not
    // change the precision or blend space of packed/encoded attachments.
    if ((packed10(rt.pixelFormat) || gamma8(rt.pixelFormat)) && rt.blendingEnabled)
        return reject(14);
    unsigned mask=(rt.writeMask&MTLColorWriteMaskRed ? (rgba ? 0xff:0xff0000):0) |
                  (rt.writeMask&MTLColorWriteMaskGreen ? 0xff00:0) |
                  (rt.writeMask&MTLColorWriteMaskBlue ? (rgba ? 0xff0000:0xff):0) |
                  (rt.writeMask&MTLColorWriteMaskAlpha ? 0xff000000u:0);
    if (rt.blendingEnabled && (rt.rgbBlendOperation!=MTLBlendOperationAdd ||
        rt.alphaBlendOperation!=MTLBlendOperationAdd || rt.sourceRGBBlendFactor!=MTLBlendFactorOne ||
        rt.sourceAlphaBlendFactor!=MTLBlendFactorOne ||
        rt.destinationRGBBlendFactor!=MTLBlendFactorOneMinusSourceAlpha ||
        rt.destinationAlphaBlendFactor!=MTLBlendFactorOneMinusSourceAlpha)) return reject(14);
    state->_s29Write=fp16 ? unsigned(rt.writeMask):mask;
    auto &plans=state->_s29Programs[0];
    auto &reader=*const_cast<air::Reader *>(llvmReader);
    // Every variant has its own LLVM context. No LLVM pointers survive
    // PSO creation, and neither compilation nor IR parsing occurs in draw.
    std::unique_ptr<air::Module> variants[2][air::Condition::capacity];
    bool specialized=false;
    std::vector<std::string> live;
    // Take the union of inputs read by every supported fragment arm.
    // Unproved arms always replay the unmodified XCM functions.
    for (unsigned i:{1u,0u}) {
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
        auto constants=flags(fn);
        auto parse=[&](unsigned arm) {
            auto &ptr=variants[i][arm];
            ptr=std::make_unique<air::Module>(reader);
            if (i) for (unsigned k=1;k<8;k++) {
                auto *extra=d.colorAttachments[k];
                if (extra.pixelFormat!=MTLPixelFormatInvalid && extra.writeMask==MTLColorWriteMaskNone)
                {
                    ptr->maskedTargets|=1u<<k;
                    if (!arm) countPass(PassStat::Zero);
                }
            }
            bool ok=ptr->parse((const char *)bc.p,bc.n,entry,!i,constants,arm,i || !reader.canFold ? nullptr:&live);
            if (ptr->signatureBit) mark(14,ptr->signatureBit);
            if (ptr->initializers) why(Why::FCInit,ptr->initializers);
            if (ptr->specialized) why(Why::FCOK);
            if (ptr->failure==air::Module::Init) {
                why(Why::FCBad);
                why(Why(unsigned(Why::FCMeta)+ptr->initStage));
            } else if (ptr->failure==air::Module::Type) why(Why::FCType);
            if (ptr->failure==air::Module::Opcode && ptr->rejectedOp==air::Call)
                why(Why(unsigned(Why::Read)+ptr->callGroup));
            if (ptr->local) observe(ExecStat::Stack);
            if (ptr->promoted) observe(ExecStat::Promote);
            if (ptr->helpers) observe(ExecStat::Inline,ptr->helpers);
            if (ptr->pruned) observe(ExecStat::Prune);
            return ok;
        };
        bool parsed=parse(0);
        auto &module=*variants[i][0];
        if (module.hadBranch) note(PathStat::Branch);
        if (module.hadSelect) note(PathStat::Select);
        if (module.hadPhi) note(PathStat::Phi);
        if (module.hadSwitch) track(OutStat::Switch);
        if (module.reduced) track(OutStat::Intrinsic,module.reduced);
        if (module.cond.masked) track(OutStat::Flag);
        if (module.cond.size()>2) track(OutStat::Multi);
        if (module.cond.bytes && !module.cond.cases) track(OutStat::Cmp);
        if (module.cond.cases) observe(ExecStat::Table);
        if (module.cond.indexed) observe(ExecStat::Vid);
        auto &test=state->_s29Test[i];
        test=module.cond;
        if (!i && test.size()*state->_s29Test[1].size()>air::Condition::capacity) {
            track(OutStat::Limit);return stage(1);
        }
        // The first case can require a helper absent from later cases.
        // Keep unsupported slots empty. Never substitute the closest case.
        bool any=parsed;
        for (unsigned a=1;a<test.size();a++) {
            if (!parse(a) || variants[i][a]->cond!=test) variants[i][a].reset();
            else any=true;
        }
        if (!any) {
            using M=air::Module;
            if (module.failure==M::Flow) {
                note(i ? PathStat::FFlow:PathStat::VFlow);
                track(module.limit ? OutStat::Limit:module.perPixel ? OutStat::Varying:OutStat::Opaque);
            }
            if (module.failure==M::Opcode) {
                note(i ? PathStat::FOp:PathStat::VOp);
                observe(ExecStat(unsigned(ExecStat::Local)+unsigned(module.reason)));
            }
            ++diagCounts[module.failure==M::Unset ? Unset:module.failure==M::Type ? BadType:
                         module.failure==M::Init ? Ctor:module.failure==M::Flow ? Flow:
                         module.failure==M::Opcode ? Op:Args];
            if ((module.failure==M::Unset || module.failure==M::Type) && module.constantIndex<128)
                mark(8+module.constantIndex/32,module.constantIndex%32);
            if (module.failure==M::Opcode)
                mark(15,module.rejectedOp==air::Call ? 31:std::min(30u,module.rejectedOp));
            // Bits 12..15 of the bounded pipeline tag identify the
            // first rejected fragment family without retaining client AIR.
            if (i) {
                unsigned detail=module.failure==M::Flow ? (module.limit ? 1u:module.perPixel ? 2u:3u):
                    module.failure==M::Opcode ? (module.rejectedOp==air::Call ?
                    4u+std::min(7u,module.callGroup):12u):module.failure==M::Signature ? 13u:14u;
                state->_s30Reject|=detail<<12;
            }
            if (module.missingFlag) return reject(10);
            return stage(1);
        }
        if (module.simplified) note(PathStat::Simplified);
        if (test.bytes) note(PathStat::Uniform);
        specialized|=module.specialized;
        if (module.typed) ++diagCounts[Typed];
        if (module.vector) ++diagCounts[Vector];
        if (!parsed) variants[i][0].reset();
        if (i && reader.canFold) for (const auto &alt:variants[i]) if (alt) {
            for (unsigned k=0;k<reader.CountParams(alt->fn);k++) {
                const auto &arg=alt->args[k];
                if (arg.find("\"air.fragment_input\"")==std::string::npos ||
                    !reader.GetFirstUse(reader.GetParam(alt->fn,k))) continue;
                auto label=air::Module::label(arg);
                if (label.empty()) return stage(1);
                if (std::find(live.begin(),live.end(),label)==live.end()) live.push_back(label);
            }
        }
    }
    unsigned channels=std::max(narrow(rt.pixelFormat),halfChannels(rt.pixelFormat));
    unsigned nv=state->_s29Test[0].size(),nf=state->_s29Test[1].size();
    // SnapMetal 8fe64cb RenderPass.m validates each active target. The
    // X2-85 package only exports one colour. Repeat the same side-effect-
    // free geometry per output into unpublished images. No shader stores,
    // framebuffer fetch, or cross-target aliasing are admitted here.
    unsigned colors=0;
    for (auto &v:variants[1]) if (v) {
        if (colors && colors!=v->colors) return reject(15);
        colors=v->colors;
    }
    if (!(colors&1)) return reject(15);
    if (colors!=1) {
        countPass(PassStat::MRT);
        if (colors&2) countPass(PassStat::Slot1);
        if (colors&4) countPass(PassStat::Slot2);
        if (rt.writeMask!=MTLColorWriteMaskAll || rt.blendingEnabled) return reject(15);
    }
    for (unsigned slot=0;slot<3;slot++) if (colors&(1u<<slot)) {
        auto *t=d.colorAttachments[slot];
        MTLPixelFormat f=t.pixelFormat;
        if (slot && (t.writeMask!=MTLColorWriteMaskAll || t.blendingEnabled ||
            (f!=MTLPixelFormatBGRA8Unorm && !redFirst(f) && !halfChannels(f)))) return reject(15);
        state->_s29Formats[slot]=f;
        state->_s29Programs[slot].resize(nv*nf);
    }
    state->_s29Colors=colors;
    bool anyVertex=false,anyFragment=false,ready=false,byID=false,arithmetic=false;
    for (unsigned v0=0;v0<nv;v0++) for (unsigned f0=0;f0<nf;f0++) {
        auto &vmod=variants[0][v0],&fmod=variants[1][f0];
        if (!vmod || !fmod) continue;
        vmod->budget=fmod->budget=1024;
        auto &plan=plans[v0*nf+f0];
        if (!vmod->vertex(plan,fmod.get())) continue;
        anyVertex=true;
        bool all=true;
        for (unsigned slot=1;slot<3;slot++) if (colors&(1u<<slot))
            state->_s29Programs[slot][v0*nf+f0]=plan;
        for (unsigned slot=0;slot<3;slot++) if (colors&(1u<<slot)) {
            auto &out=state->_s29Programs[slot][v0*nf+f0];
            auto fmt=state->_s29Formats[slot];
            unsigned lanes=slot ? std::max(narrow(fmt),halfChannels(fmt)):channels;
            fmod->budget=1024;
            if (!fmod->fragment(out,lanes && !rt.blendingEnabled ? lanes:4,slot) ||
                (out.rows && (rt.blendingEnabled || narrow(fmt)!=out.rows)) ||
                (out.clampOutput && (rt.blendingEnabled || halfChannels(fmt))) ||
                (out.halfStore && (rt.blendingEnabled || !halfChannels(fmt)))) {all=false;break;}
            if (out.halfStore || out.flatHalf) note(PathStat::Half);
        }
        if (!all) continue;
        anyFragment=true;
        for (unsigned slot=1;slot<3;slot++) if (colors&(1u<<slot))
            state->_s29Programs[slot][v0*nf+f0].valid=true;
        byID|=vmod->byID;
        arithmetic|=fmod->arithmetic;
        plan.valid=ready=true;
    }
    if (!anyVertex) {++airCounts[1];return fail(18);}
    if (!anyFragment) {++airCounts[2];return fail(21);}
    if (!ready) return reject(14);
    if (specialized) ++airCounts[25];
    if (byID) track(OutStat::Fold);
    if (arithmetic) track(OutStat::Arith);
    note(PathStat::Ready);
    if (fp16) ++routeCounts[HalfPS];
    if (narrow(rt.pixelFormat)) ++routeCounts[NarrowPS];
    ++airCounts[24];
    countPass(PassStat::Translate);
    state->_s29Layout=[d.vertexDescriptor copy];
    state->_s29Format=rt.pixelFormat;
    return true;
}
// Mip and slice are relative to the XCM handle, including views. Like
// SnapMetal's AdrenoBlitTexture, check the selected extent before doing
// pitch arithmetic. Preserve the 2880 x 1920 bound of the X2 IB.
static NSUInteger extentAt(NSUInteger n,NSUInteger level) {
    return !n || level>31 ? 0:std::max<NSUInteger>(1,n>>level);
}
static bool usable(XcmTexture *t,bool target=false,NSUInteger level=0,NSUInteger slice=0) {
    if (![t isKindOfClass:XcmTexture.class] || !t->_handle || t->_iosurfacePlane ||
        t->_iosurfaceIsYCbCrBacking || !t->_width || !t->_height || !t->_arrayLength ||
        level>=t->_mipLevels || slice>=t->_arrayLength || level>31) return false;
    bool array=t->_textureType==MTLTextureType2DArray;
    auto w=extentAt(t->_width,level),h=extentAt(t->_height,level);
    if (!w || !h || w>4096 || h>4096 || w*h>2880*1920 || t->_sampleCount!=1 ||
        (array ? !target:(t->_textureType!=MTLTextureType2D || t->_arrayLength!=1)) ||
        t->_depth!=1 ||
        (t->_options&MTLResourceStorageModeMask)==MTLResourceStorageModeMemoryless ||
        (t->_pixelFormat!=MTLPixelFormatBGRA8Unorm && !redFirst(t->_pixelFormat) &&
         !(wideFormat(t->_pixelFormat) &&
           (target || t->_width*t->_height<=2880*960)))) return false;
    if ((array || t->_mipLevels!=1) &&
        (allocation(t)->_iosurface || allocation(t)->_buffer || t->_iosurfaceInPlace)) return false;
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
        } else if (t->_pixelFormat!=MTLPixelFormatBGRA8Unorm && t->_pixelFormat!=MTLPixelFormatBGRA8Unorm_sRGB) return false;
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
// use the original encoder. A constant read-only test can be folded below.
static bool passive(MTLRenderPassAttachmentDescriptor *a,XcmTexture *target,NSUInteger w,NSUInteger h,
                    bool color=false) {
    if (a.resolveTexture || a.storeActionOptions) return false;
    if (!a.texture) return true;
    auto *t=(XcmTexture *)a.texture;
    // SnapMetal RenderPass.m: compare selected slices, not allocation
    // dimensions. An active test requires additional checks in Batch.
    if (color) {why(Why::Extra);countPass(PassStat::Declared);}
    if (![t isKindOfClass:XcmTexture.class] || !t->_handle || t->_sampleCount!=1 ||
        t->_depth!=1 || (t->_textureType!=MTLTextureType2D && t->_textureType!=MTLTextureType2DArray) ||
        a.level>=t->_mipLevels || a.slice>=t->_arrayLength || a.depthPlane) {why(Why::Plane);return false;}
    auto *base=allocation(t);
    if (base==allocation(target) || t->_handle==target->_handle || base->_buffer || base->_iosurface ||
        t->_buffer || t->_iosurface) {why(Why::Alias);return false;}
    auto aw=extentAt(t->_width,a.level),ah=extentAt(t->_height,a.level);
    // Like SnapMetal RenderPass.m, require coverage of the render area.
    // A stored clear on a larger plane could clobber the untouched rim.
    if (aw<w || ah<h) {countPass(PassStat::Smaller);why(Why::Size);return false;}
    if (aw>w || ah>h) {
        countPass(PassStat::Larger);
        if (a.storeAction!=MTLStoreActionDontCare && a.loadAction!=MTLLoadActionLoad) {
            why(Why::Size);return false;
        }
    }
    if (a.level || a.slice) why(Why::Mip);
    if (a.storeAction==MTLStoreActionDontCare ||
        (a.storeAction==MTLStoreActionStore && a.loadAction==MTLLoadActionLoad)) {
        why(Why::Ignored);countPass(PassStat::Passive);return true;
    }
    // For slots not written by a validated pipeline, preserve
    // observable auxiliary clears with the original XCM store semantics.
    if (a.storeAction==MTLStoreActionStore && a.loadAction==MTLLoadActionClear &&
        (t->_options&MTLResourceStorageModeMask)!=MTLResourceStorageModeMemoryless) return true;
    why(Why::Store);return false;
}
// Guoguang eaa3489 distinguishes extent, store, resolve and layout failures.
// Snapshot the first reason on the owning command, never the descriptor.
static bool candidate(MTLRenderPassDescriptor *p,unsigned *check=nullptr,bool encoding=false) {
    auto reject=[&](Cost::AttachmentCheck c) {
        if (check) *check=c;
        return false;
    };
    if (!active.load() || !p) return reject(Cost::NoTarget);
    auto *a=p.colorAttachments[0];
    auto *t=(XcmTexture *)a.texture;
    if (![t isKindOfClass:XcmTexture.class]) {
        mark(14,t ? 9:8);refused(BadTarget);return reject(Cost::NoTarget);
    }
    if (t->_mipLevels>1) observe(ExecStat::Mip);
    if (t->_textureType==MTLTextureType2DArray || t->_arrayLength>1) observe(ExecStat::Array);
    if (t->_sampleCount!=1) observe(ExecStat::Multi);
    if (t->_depth!=1 || t->_textureType==MTLTextureType3D) observe(ExecStat::Volume);
    if (p.depthAttachment.texture || p.stencilAttachment.texture) observe(ExecStat::Depth);
    if (a.level) observe(ExecStat::Level);
    if (a.slice) observe(ExecStat::Slice);
    auto w=extentAt(t->_width,a.level),h=extentAt(t->_height,a.level);
    if (!usable(t,true,a.level,a.slice) || w>2880 || h>1920) {
        // Share the barrier mask's unused high bits. Distinguish an
        // absent color pass from layout limits without logging handles.
        if (!t->_handle) mark(14,9);
        else {
            if (!w || !h || w>2880 || h>1920) mark(14,10);
            if (t->_sampleCount!=1 || t->_textureType!=MTLTextureType2D || t->_depth!=1 ||
                t->_mipLevels!=1 || t->_arrayLength!=1) mark(14,11);
            if (t->_iosurfacePlane || t->_iosurfaceIsYCbCrBacking) mark(14,12);
            if (t->_buffer || t->_iosurfaceInPlace) mark(14,13);
            if ((t->_options&MTLResourceStorageModeMask)==MTLResourceStorageModeMemoryless) mark(14,14);
            if (t->_pixelFormat!=MTLPixelFormatBGRA8Unorm && !redFirst(t->_pixelFormat) &&
                !wideFormat(t->_pixelFormat)) mark(14,15);
            auto sw=t->_swizzle;
            if (sw.red!=MTLTextureSwizzleRed || sw.green!=MTLTextureSwizzleGreen ||
                sw.blue!=MTLTextureSwizzleBlue || sw.alpha!=MTLTextureSwizzleAlpha) mark(14,16);
        }
        refused(BadTarget);
        if (!t->_handle) return reject(Cost::NoTarget);
        if (!w || !h || w>2880 || h>1920) return reject(Cost::Size);
        if (t->_pixelFormat!=MTLPixelFormatBGRA8Unorm && !redFirst(t->_pixelFormat) &&
            !wideFormat(t->_pixelFormat)) return reject(Cost::Format);
        return reject(Cost::LayoutRejected);
    }
    if (a.resolveTexture || a.depthPlane) return reject(Cost::Resolve);
    if (a.storeActionOptions || (a.storeAction!=MTLStoreActionStore &&
        !(encoding && a.storeAction==MTLStoreActionUnknown))) return reject(Cost::StoreAction);
    if (a.loadAction!=MTLLoadActionClear && a.loadAction!=MTLLoadActionLoad &&
        a.loadAction!=MTLLoadActionDontCare) return reject(Cost::LoadAction);
    if (p.visibilityResultBuffer) return reject(Cost::Visibility);
    // SnapMetal 8fe64cb AdrenoFillCommands checks the actual render area.
    // For a smaller pass preserve the untouched texels via LOAD. A partial
    // clear, an array of render targets or a resolve still belongs to XCM.
    NSUInteger rw=p.renderTargetWidth ?: w,rh=p.renderTargetHeight ?: h;
    if (p.renderTargetArrayLength>1 || rw>w || rh>h ||
        ((rw<w || rh<h) && a.loadAction!=MTLLoadActionLoad)) return reject(Cost::Area);
    if (p.rasterizationRateMap || p.tileWidth || p.tileHeight || p.imageblockSampleLength ||
        p.threadgroupMemoryLength) return reject(Cost::Tiling);
    if ([p getSamplePositions:nullptr count:0]) return reject(Cost::Sampling);
    if (!passive(p.depthAttachment,t,rw,rh) || !passive(p.stencilAttachment,t,rw,rh)) {
        ++pipeCounts[DepthActive];return reject(Cost::Depth);
    }
    for (unsigned i=1;i<8;i++) {
        auto *a=p.colorAttachments[i];
        if (!passive(a,t,rw,rh,true)) {++pipeCounts[ExtraActive];return reject(Cost::Extra);}
        if (!a.texture) continue;
        for (unsigned j=1;j<i;j++) {
            auto *other=(XcmTexture *)p.colorAttachments[j].texture;
            if (other && allocation(other)==allocation((XcmTexture *)a.texture)) {
                why(Why::Alias);return reject(Cost::Aliased);
            }
        }
    }
    for (unsigned i=0;i<4;i++) if (p.sampleBufferAttachments[i].sampleBuffer) return reject(Cost::Sampling);
    return true;
}
struct Binding {
    XcmBuffer *buffer=nil;
    NSData *bytes=nil;
    size_t offset=0;
    bool read(size_t start,void *out,size_t count) const {
        auto reject=[](DiagStat i) {++diagCounts[i];return false;};
        size_t n=bytes.length;
        const void *ptr=bytes.bytes;
        DiagStat source=Inline;
        if (buffer) {
            if (![buffer isKindOfClass:XcmBuffer.class] || !buffer->_handle) return reject(NoMap);
            auto mode=buffer->_options&MTLResourceStorageModeMask;
            if (mode!=MTLResourceStorageModeShared && mode!=MTLResourceStorageModeManaged)
                return reject(Private);
            n=buffer->_length;
            // Read the same owner XCM will use at commit. A NoCopy shadow
            // is refreshed *after* drain. Get only the required bytes from
            // its owner without flipping _contentsAccessed or copying the
            // entire allocation for every component.
            if (buffer->_fallbackPtr && (buffer->_fallbackAliased ||
                (!buffer->_contentsAccessed && !buffer->_fallbackReadOnly))) {
                n=std::min<size_t>(n,buffer->_fallbackLen);
                ptr=buffer->_fallbackPtr;
                source=buffer->_fallbackAliased ? Direct:Mirror;
            } else {
                ptr=xm2v_buffer_contents(buffer->_handle);
                source=Shared;
            }
        } else if (!bytes) return reject(Unbound);
        if (!ptr) return reject(NoMap);
        if (offset>n || start>n-offset || count>n-offset-start) return reject(Bounds);
        memcpy(out,(const char *)ptr+offset+start,count);
        ++diagCounts[source];
        return true;
    }
};
// SnapMetal's row copies, restricted to the layouts proved in usable().
// Only an in-place XCM mapping has a coherent host owner without a
// write-back. A shadow can be newer than its IOSurface, even within a CB.
static bool readPlane(XcmTexture *t,uint8_t *out,size_t row,size_t bytes,bool ordered=false) {
    IOSurfaceRef s=t->_iosurface;
    IOSurfaceLockOptions flags=kIOSurfaceLockReadOnly;
    if (ordered) flags|=kIOSurfaceLockAvoidSync;
    uint32_t from=0,to=0;
    if (IOSurfaceLock(s,flags,&from)!=kIOReturnSuccess) {
        note(PathStat::Lock);return false;
    }
    void *base=nullptr;
    size_t pitch=0,alloc=IOSurfaceGetAllocSize(s);
    uintptr_t root=(uintptr_t)IOSurfaceGetBaseAddress(s);
    bool ok=root && xcmIOSurfacePlaneLayout(s,0,t->_width,t->_height,t->_pixelFormat,&base,&pitch);
    size_t off=(uintptr_t)base-root;
    if (ok && (uintptr_t)base>=root && off<=alloc && pitch>=bytes && bytes<=alloc-off &&
        t->_height-1<=(alloc-off-bytes)/pitch) {
        for (size_t y=0;y<t->_height;y++) memcpy(out+row*y,(uint8_t *)base+pitch*y,bytes);
    } else {note(PathStat::Layout);ok=false;}
    if (IOSurfaceUnlock(s,flags,&to)!=kIOReturnSuccess || (ordered && from!=to)) {
        note(PathStat::Lock);return false;
    }
    if (ok) note(PathStat::Rows);
    return ok;
}
// Private textures can reject getBytes. Use an isolated bridge queue
// (no recursive Surface encoder), a padded shared buffer and a bounded
// completion wait. One outstanding scratch allocation per process.
static bool stageRead(XcmTexture *t,uint8_t *out,size_t row,size_t bytes,NSUInteger level,NSUInteger slice) {
    auto width=extentAt(t->_width,level),height=extentAt(t->_height,level);
    static std::atomic<bool> busy{false};
    if (busy.exchange(true)) {note(PathStat::Pending);return false;}
    note(PathStat::Stage);
    size_t pitch=(bytes+255)&~size_t(255),size=pitch*height;
    auto *dev=xcmDeviceHandle();
    auto *buf=dev ? xm2v_buffer_new(dev,size,MTLResourceStorageModeShared,nullptr):nullptr;
    auto *q=buf ? xm2v_queue_new(dev):nullptr;
    auto *cmd=q ? xm2v_command_buffer_new(q):nullptr;
    auto *enc=cmd ? xm2v_blit_encoder_new(cmd):nullptr;
    bool copy=enc && xm2v_blit_encoder_copy_texture_to_buffer(enc,t->_handle,slice,level,0,0,0,
                      width,height,1,buf,0,pitch,size,0);
    bool sent=enc && xm2v_blit_encoder_end(enc) && copy && xm2v_command_buffer_commit(cmd);
    auto finish=^{
        if (cmd) xm2v_command_buffer_release(cmd);
        if (q) xm2v_queue_release(q);
        if (buf) xm2v_buffer_release(buf);
        busy.store(false);
    };
    bool done=sent && xm2v_command_buffer_wait_until_completed(cmd,25);
    if (sent && !done && xm2v_command_buffer_status(cmd)<MTLCommandBufferStatusCompleted) {
        note(PathStat::TimeOut);
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY,0),^{
            __attribute__((objc_precise_lifetime)) XcmTexture *owner=t;
            (void)owner;
            xm2v_command_buffer_wait_until_completed(cmd,0);
            finish();
        });
        return false;
    }
    auto *ptr=done ? (uint8_t *)xm2v_buffer_contents(buf):nullptr;
    if (ptr) {
        for (size_t y=0;y<height;y++) memcpy(out+row*y,ptr+pitch*y,bytes);
        note(PathStat::StageOK);
    }
    bool ok=ptr!=nullptr;
    finish();
    return ok;
}
static bool textureRead(XcmTexture *t,unsigned *dst,size_t row,bool source=false,
                        const PendingImage *prior=nullptr,NSUInteger level=0,NSUInteger slice=0,
                        XcmCommandBuffer *orderedOwner=nil) {
    auto width=extentAt(t->_width,level),height=extentAt(t->_height,level);
    auto f=t->_pixelFormat;
    size_t bytes=width*(narrow(f) ?: (2*halfChannels(f) ?: 4));
    if (!dst || row<width*(wideFormat(f) ? 8:4) || !bytes || !height ||
        row>SIZE_MAX/height) return false;
    bool priv=privateStorage(t);
    if (source) {
        note(PathStat::Src);
        if (priv) note(PathStat::Priv);
        if (t->_iosurface) note(PathStat::IOS);
    }
    auto *out=(uint8_t *)dst;
    bool ok=false;
    if (prior) {
        if (!prior->copy(t,out,row,bytes,height)) {track(OutStat::Alias);return false;}
        track(source ? OutStat::Forward:OutStat::Load);
        ok=true;
    } else if (orderedOwner && t->_iosurface) {
        if (!t->_iosurfaceInPlace || !readPlane(t,out,row,bytes,true))
            return SharedReads::deny(orderedOwner,Cost::Lock);
        orderedOwner->_s30Cost.add(Cost::Shared,1);
        orderedOwner->_s30Cost.add(Cost::KiB,(bytes*height+1023)/1024);
        ok=true;
    } else {
        if (t->_iosurface) [t syncFromIOSurfaceIfNeeded];
        ok=source && t->_iosurfaceInPlace && readPlane(t,out,row,bytes);
    }
    if (!ok && (!priv || t->_iosurfaceInPlace)) {
        ok=xm2v_texture_get_bytes(t->_handle,dst,row,row*height,0,0,0,width,height,1,level,slice);
        if (source) note(ok ? PathStat::DirectOK:PathStat::DirectFail);
        if (!ok && source) {
            const char *e=xm2v_last_error() ?: "";
            note(strcasestr(e,"pitch") || strcasestr(e,"row") ? PathStat::Pitch:
                 strcasestr(e,"unsupported") || strcasestr(e,"private") ||
                 strcasestr(e,"storage") ? PathStat::UnsupportedRead:PathStat::OtherRead);
        }
    }
    if (!ok && ((!source && !priv) || !stageRead(t,out,row,bytes,level,slice))) return false;
    audit(Audit::CpuRead);
    if (narrow(f) || (wideFormat(f) && f!=MTLPixelFormatRGBA16Float)) audit(Audit::Convert);
    if (wideFormat(t->_pixelFormat) && t->_pixelFormat!=MTLPixelFormatRGBA16Float) {
        for (size_t y=0;y<height;y++) expandWide(t->_pixelFormat,(uint8_t *)dst+y*row,width);
        return true;
    }
    unsigned n=narrow(t->_pixelFormat);
    if (n) {
        // Expand backwards in the same row. Metal supplies zero for
        // missing G/B and one for missing alpha on a normalized texture.
        for (size_t y=0;y<height;y++) {
            unsigned *d=dst+y*(row/4);
            const auto *in=(const unsigned char *)d;
            for (size_t x=width;x--;) d[x]=0xff000000u|in[n*x]|(n==2 ? in[n*x+1]<<8:0);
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
    NSUInteger level=0,slice=0,width=0,height=0;
    size_t pitch=11520;
    bool fp16=false,inactive=false;
    size_t extent=0;
    unsigned jobs=0,kinds=0;
    bool ordered=false,blindLoad=false,priorTarget=false,restored=false;
    MTLScissorRect replacement{};
    unsigned slot=0,colors=1;
    MTLDepthStencilDescriptor *depthState=nil;
    unsigned frontRef=0,backRef=0;
    static bool compare(MTLCompareFunction f,double a,double b) {
        switch (f) {
            case MTLCompareFunctionAlways:return true;
            case MTLCompareFunctionNever:return false;
            case MTLCompareFunctionEqual:return a==b;
            case MTLCompareFunctionNotEqual:return a!=b;
            case MTLCompareFunctionLess:return a<b;
            case MTLCompareFunctionLessEqual:return a<=b;
            case MTLCompareFunctionGreater:return a>b;
            case MTLCompareFunctionGreaterEqual:return a>=b;
            default:return false;
        }
    }
    // SnapMetal RenderPass.m keeps depth and stencil load/store actions
    // separate. The X2 package has no writable Z/S attachment. Only fold
    // a test if every covered sample sees the same unchanged clear value.
    bool tests(const float *data,bool &pass) {
        if (!depthState) return true;
        countPass(PassStat::DepthTest);
        auto *da=attachments.depthAttachment;
        auto *sa=attachments.stencilAttachment;
        bool depth=true;
        if (da.texture) {
            if (depthState.depthWriteEnabled) return false;
            auto f=depthState.depthCompareFunction;
            if (f>MTLCompareFunctionAlways) return false;
            depth=f!=MTLCompareFunctionNever;
            if (depth && f!=MTLCompareFunctionAlways) {
                if (da.loadAction!=MTLLoadActionClear ||
                    (da.texture.pixelFormat!=MTLPixelFormatDepth32Float &&
                     da.texture.pixelFormat!=MTLPixelFormatDepth32Float_Stencil8) ||
                    !(da.clearDepth>=0 && da.clearDepth<=1)) return false;
                // No interpolation approximation: one exactly represented
                // term in Z and W=1 at every vertex, including strip repeats.
                float z=0;
                for (unsigned i=0;i<6;i++) {
                    float clip[2]{};
                    for (unsigned k=0;k<2;k++) for (unsigned j=0;j<4;j++) {
                        float m=data[4*j+2+k],v=data[32+i*8+j];
                        if (!v || !m) continue;
                        if (clip[k] || (m!=1 && m!=-1 && v!=1 && v!=-1)) return false;
                        clip[k]=m*v;
                    }
                    if (clip[1]!=1 || !(clip[0]>=0 && clip[0]<=1) || (i && clip[0]!=z)) return false;
                    z=clip[0];
                }
                depth=compare(f,z,float(da.clearDepth));
            }
        }
        if (sa.texture) {
            countPass(PassStat::Stencil);
            auto test=[&](MTLStencilDescriptor *s,unsigned ref,bool &v) {
                if (!s) {v=true;return true;}
                if (s.writeMask && (s.stencilFailureOperation!=MTLStencilOperationKeep ||
                    s.depthFailureOperation!=MTLStencilOperationKeep ||
                    s.depthStencilPassOperation!=MTLStencilOperationKeep)) return false;
                auto f=s.stencilCompareFunction;
                if (f>MTLCompareFunctionAlways) return false;
                if (f!=MTLCompareFunctionAlways && f!=MTLCompareFunctionNever &&
                    (sa.loadAction!=MTLLoadActionClear ||
                     (sa.texture.pixelFormat!=MTLPixelFormatStencil8 &&
                      sa.texture.pixelFormat!=MTLPixelFormatDepth32Float_Stencil8))) return false;
                unsigned mask=s.readMask&255;
                v=compare(f,ref&mask,sa.clearStencil&mask);
                return true;
            };
            bool front,back;
            if (!test(depthState.frontFaceStencil,frontRef,front) ||
                !test(depthState.backFaceStencil,backRef,back) || front!=back) return false;
            depth&=front;
        }
        pass=depth;
        countPass(pass ? PassStat::DepthPass:PassStat::DepthFail);
        return true;
    }
    MTLRenderPassDescriptor *attachments=nil;
    // A later clear cannot supply a sampled value to the current shader.
    bool clearAux(XcmCommandBuffer *cb) {
        MTLRenderPassDescriptor *extra=nil;
        for (unsigned i=1;i<8;i++) {
            if (colors&(1u<<i)) continue;
            auto *a=attachments.colorAttachments[i];
            if (!a.texture || a.loadAction!=MTLLoadActionClear || a.storeAction!=MTLStoreActionStore) continue;
            if (!extra) extra=[MTLRenderPassDescriptor new];
            extra.colorAttachments[i]=a;
        }
        auto save=[](MTLRenderPassAttachmentDescriptor *a) {
            return a.texture && a.loadAction==MTLLoadActionClear && a.storeAction==MTLStoreActionStore;
        };
        auto *depth=attachments.depthAttachment;
        auto *stencil=attachments.stencilAttachment;
        if (save(depth) || save(stencil)) {
            if (!extra) extra=[MTLRenderPassDescriptor new];
            if (save(depth)) extra.depthAttachment=depth;
            if (save(stencil)) extra.stencilAttachment=stencil;
            countPass(PassStat::DSStore);
        }
        if (!extra) return true;
        auto enc=[cb s29Legacy:extra];
        if (!enc) return false;
        [enc endEncoding];
        cb->_s29Blocked=YES; // auxiliary write cuts forwarding history
        why(Why::StoreOK);
        return true;
    }
    PendingImage *prior=nullptr;
    XcmCommandBuffer *owner=nil;
    SharedReads shared;
    bool dependency(XcmTexture *t,NSUInteger mip,NSUInteger layer,MTLTextureUsage use,
                    const PendingImage *&src) {
        countPass(PassStat::Fetched);
        if (prior->resolve(t,mip,layer,src)) {
            if (src && src->region.width && use!=MTLTextureUsageRenderTarget) {
                audit(Audit::UnprovedSample);countPass(PassStat::Unknown);
                return SharedReads::deny(owner,Cost::Overlap);
            }
            countPass(src ? PassStat::History:PassStat::Fresh);return true;
        }
        if (independent(owner,t,mip,layer,use)) {countPass(PassStat::Fresh);return true;}
        if (t->_iosurface && shared.allow(owner,t,mip,layer,use)) {
            countPass(PassStat::Fresh);return true;
        }
        audit(use==MTLTextureUsageShaderRead ? Audit::UnprovedSample:Audit::UnprovedLoad);
        auto *base=allocation(t);
        if (!base) audit(Audit::Other);
        else if (t->_s29Root) audit(Audit::View);
        else if (base->_iosurface || base->_buffer) audit(Audit::External);
        else if (!owner || owner->_s29UnknownWrites || owner->_s29Blocked) audit(Audit::UnknownPrefix);
        else if (!owner->_s29First || pending.load()!=1) audit(Audit::Busy);
        else {
            bool written=false;
            for (unsigned i=0;i<owner->_s29Count;i++)
                written|=owner->_s29Writes[i]==base || owner->_s29Writes[i]->_handle==base->_handle;
            audit(written ? Audit::SameWriter:Audit::Private);
        }
        countPass(PassStat::Unknown);return false;
    }
    // A pending XCM draw into the very same target cannot be sampled.
    // A later opaque rectangle can still overwrite its own texels in queue
    // order. Require the identical object, no views and no opaque producers.
    bool replacesPrior() const {
        if (colors!=1 || !target->_iosurfaceInPlace || !target->_iosurface || !target->_buffer ||
            target->_s29Root || target->_s30Opaque || level || slice ||
            target->_pixelFormat!=MTLPixelFormatBGRA8Unorm ||
            !(target->_usage&MTLTextureUsageRenderTarget) || (target->_usage&MTLTextureUsageShaderWrite) ||
            !owner->_s29First || !owner->_s29Draining || pending.load()!=1 || owner->_s29UnknownWrites ||
            owner->_s29Blocked || owner->_s30OpaqueBuffers) return false;
        bool exact=false;
        for (unsigned i=0;i<owner->_s29Count;i++) {
            auto *t=owner->_s29Writes[i];
            if (t==target) {
                if (owner->_s30WrittenMip[i] || owner->_s30WrittenSlice[i]) return false;
                exact=true;continue;
            }
            if (!t || !t->_handle || t->_handle==target->_handle ||
                (t->_iosurface && IOSurfaceGetID(t->_iosurface)==IOSurfaceGetID(target->_iosurface)) ||
                (t->_buffer && (!t->_iosurface || t->_buffer->_handle==target->_buffer->_handle))) return false;
        }
        return exact;
    }
    // Only ordinary, copied vertex/index buffers can be independent of a
    // pending write to this IOSurface. A prior binding may itself be writable.
    bool externalBlocked(XcmBuffer *b) const {
        if (!b || !ordered || prior->buffersSafe) return false;
        // A replayed render into another image need not invalidate a
        // separate quad index/vertex allocation. Never infer disjointness
        // from the size of a NoCopy range or from a texture view.
        auto block=[&](Cost::Block reason) {SharedReads::deny(owner,reason);return true;};
        if (!target->_iosurfaceInPlace || owner->_s30OpaqueBuffers ||
            !owner->_s29First || !owner->_s29Draining || !owner->_s29Count ||
            owner->_s29UnknownWrites || owner->_s29Blocked || pending.load()!=1 ||
            ![b isKindOfClass:XcmBuffer.class] || !b->_handle || b->_fallbackPtr || !b->_s30Owned ||
            (b->_options&MTLResourceStorageModeMask)!=MTLResourceStorageModeShared) return block(Cost::InputLayout);
        for (unsigned i=0;i<owner->_s30Bound;i++)
            if (owner->_s30Buffers[i]->_handle==b->_handle) return block(Cost::InputAlias);
        for (unsigned i=0;i<owner->_s29Count;i++) {
            auto *t=owner->_s29Writes[i];
            if (!t || !t->_handle || (t->_buffer && (!t->_iosurface || t->_buffer->_handle==b->_handle)))
                return block(Cost::InputAlias);
            if ((priorTarget || restored) && t==target) continue;
            if (t==allocation(target) || t->_handle==target->_handle ||
                (t->_iosurface && IOSurfaceGetID(t->_iosurface)==IOSurfaceGetID(target->_iosurface)))
                return block(Cost::InputAlias);
        }
        return false;
    }
    static bool hazard() {observe(ExecStat::Hazard);track(OutStat::Block);note(PathStat::Hazard);return false;}
    std::vector<unsigned> image,packet;
    bool setup(MTLRenderPassDescriptor *pass) {
        auto *a=pass.colorAttachments[slot];
        target=(XcmTexture *)a.texture;
        level=a.level;slice=a.slice;
        width=extentAt(target->_width,level);height=extentAt(target->_height,level);
        const PendingImage *load=nullptr;
        attachments=pass;
        if (a.loadAction==MTLLoadActionClear) countPass(PassStat::Clear);
        if (ordered && a.loadAction==MTLLoadActionLoad) {
            why(Why::Load);
            if (!dependency(target,level,slice,MTLTextureUsageRenderTarget,load)) {
                // Never read an unfinished writer. Only an exact opaque
                // replacement can omit the load. Checked before job zero.
                blindLoad=true;
                priorTarget=replacesPrior();
                if (priorTarget) owner->_s30Cost.fields[Cost::Denied]|=Cost::SameTarget;
                why(Why::Untracked);
            } else {
                observe(ExecStat::Load);
                if (load) why(Why::Snapshot);
                if (load && load->region.width) {
                    if (!replacesPrior()) return false;
                    replacement=load->region;
                    restored=true;
                }
            }
        }
        clip={0,0,pass.renderTargetWidth ?: width,pass.renderTargetHeight ?: height};
        vp={0,0,double(clip.width),double(clip.height),0,1};
        fp16=wideFormat(target->_pixelFormat);
        pitch=fp16 ? 23040:11520;
        extent=pitch*height;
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
        if (blindLoad) return true;
        if (a.loadAction==MTLLoadActionLoad) ++pipeCounts[Loaded];
        if (a.loadAction!=MTLLoadActionLoad) return true;
        Timed timer{owner->_s30Cost,Cost::Read};
        return textureRead(target,image.data(),pitch,false,load,level,slice,ordered ? owner:nil);
    }
    bool read(air::Ref r,bool fs,unsigned index,float &value) const {
        if (r.kind==air::Number) {value=r.number;return true;}
        if (r.kind==air::Table && !fs) {
            if (index>=r.stride || index>=r.table.size()) {++diagCounts[Bounds];return false;}
            value=r.table[index];++diagCounts[VertexID];return true;
        }
        if (r.slot>=31) return false;
        size_t off=r.offset,slot=r.slot,stride=r.stride;
        unsigned bytes=r.bytes;
        bool normalized16=false;
        if (r.kind==air::Attr && !fs) {
            auto *a=pipeline->_s29Layout.attributes[slot];
            if (!a || a.bufferIndex>=31 || a.offset>65535 || off%4) return refused(BadAttr);
            unsigned lane=off/4,components=0;
            if (a.format>=MTLVertexFormatFloat && a.format<=MTLVertexFormatFloat4)
                components=1+a.format-MTLVertexFormatFloat;
            else if (a.format>=MTLVertexFormatHalf2 && a.format<=MTLVertexFormatHalf4) {
                components=2+a.format-MTLVertexFormatHalf2;bytes=2;
            } else if (a.format>=MTLVertexFormatUChar2Normalized && a.format<=MTLVertexFormatUChar4Normalized) {
                components=2+a.format-MTLVertexFormatUChar2Normalized;bytes=1;
            } else if (a.format>=MTLVertexFormatUShort2Normalized && a.format<=MTLVertexFormatUShort4Normalized) {
                components=2+a.format-MTLVertexFormatUShort2Normalized;bytes=2;normalized16=true;
            } else if (a.format==MTLVertexFormatUCharNormalized) {
                components=1;bytes=1;
            } else if (a.format==MTLVertexFormatUShortNormalized) {
                components=1;bytes=2;normalized16=true;
            } else if (a.format==MTLVertexFormatHalf) {
                components=1;bytes=2;
            } else if (a.format==MTLVertexFormatUChar4Normalized_BGRA) {
                components=4;bytes=1;if (lane==0 || lane==2) lane=2-lane;
            }
            if (!components || lane>3) return refused(BadAttr);
            auto *layout=pipeline->_s29Layout.layouts[a.bufferIndex];
            bool constant=layout.stepFunction==MTLVertexStepFunctionConstant;
            // The adapter admits only one instance, baseInstance zero.
            bool instance=layout.stepFunction==MTLVertexStepFunctionPerInstance && layout.stepRate;
            if ((!constant && !instance && (layout.stepFunction!=MTLVertexStepFunctionPerVertex ||
                layout.stepRate!=1 || !layout.stride)) || layout.stride>65536) {
                ++diagCounts[Stride];return refused(BadAttr);
            }
            if (constant || instance) index=0;
            if (lane>=components) {value=lane==3 ? 1:0;return true;}
            off=a.offset+lane*bytes;stride=layout.stride;slot=a.bufferIndex;
        } else if (r.kind!=air::Buffer) return false;
        auto &binding=(fs ? fragment:vertex)[slot];
        if (externalBlocked(binding.buffer)) {why(Why::Buffer);return hazard();}
        unsigned char raw[4]{};
        if ((stride && index>(SIZE_MAX-off)/stride) || (target->_buffer && binding.buffer==target->_buffer) ||
            !binding.read(off+index*stride,raw,bytes)) {
            mark(fs ? 13:12,slot);return false;
        }
        if (bytes==1) value=raw[0]*(1.0f/255.0f);
        else if (normalized16) {uint16_t x;memcpy(&x,raw,2);value=x*(1.0f/65535.0f);}
        else if (bytes==2) {_Float16 h;memcpy(&h,raw,2);value=h;}
        else if (r.integerKind==1) {int32_t x;memcpy(&x,raw,4);value=float(x);}
        else if (r.integerKind==2) {uint32_t x;memcpy(&x,raw,4);value=float(x);}
        else memcpy(&value,raw,4);
        return std::isfinite(value);
    }
    // Record the source operation, not the number of bands, triangles or
    // attachments. Count only after the complete pass has published.
    unsigned originals=0;
    uint64_t visible[4]{};
    bool draw(MTLPrimitiveType type,NSUInteger first,NSUInteger count,XcmBuffer *idx,
              MTLIndexType indexType,NSUInteger offset,NSInteger base) {
        if (originals==256) return false;
        const unsigned n=originals++, old=jobs;
        if (!drawGroups(type,first,count,idx,indexType,offset,base)) return false;
        if (jobs>old) visible[n/64]|=uint64_t(1)<<(n%64);
        return true;
    }
    bool drawGroups(MTLPrimitiveType type,NSUInteger first,NSUInteger count,XcmBuffer *idx,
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
    // Layer.metal consumes two triangles. Prove their screen-space union
    // is one axis-aligned, integer rectangle. Reject perspective,
    // non-rectangular output or depth clipping. Constrain
    // the accumulated error well inside a pixel centre, including IB scaling.
    bool overwriteRect(const float *data) {
        if (jobs || replacement.width || pipeline->_blendEnabled || pipeline->_s29Write!=~0u ||
            fp16 || colors!=1 || attachments.depthAttachment.texture || attachments.stencilAttachment.texture)
            return false;
        if (vp.originX || vp.originY || vp.width!=std::round(vp.width) ||
            vp.height!=std::round(vp.height)) return false;
        unsigned x[6],y[6],left=width,top=height,right=0,bottom=0;
        for (unsigned i=0;i<6;i++) {
            auto *v=data+32+8*i;
            // The AIR lowerer packs varying inputs in use order. Apply
            // exactly the four rows consumed by Layer.vs, including
            // constant rows. Limit cancellation and require exact Z/W.
            double c[4]{},magnitude[4]{};
            for (unsigned j=0;j<4;j++) for (unsigned k=0;k<4;k++) {
                double term=double(v[j])*data[j*4+k];
                if (!std::isfinite(term) || (k==2 && term!=0) ||
                    (k==3 && term!=0 && term!=1)) return false;
                c[k]+=term;magnitude[k]+=std::abs(term);
            }
            if (c[3]!=1 || magnitude[0]>4 || magnitude[1]>4) return false;
            double u=c[0],q=c[1];
            if (!(u>=-1.000001 && u<=1.000001 && q>=-1.000001 && q<=1.000001)) return false;
            double sx=(1+u)*vp.width*.5,sy=(1-q)*vp.height*.5;
            if (std::abs(sx-std::round(sx))>.001 || std::abs(sy-std::round(sy))>.001) return false;
            x[i]=unsigned(std::round(sx));y[i]=unsigned(std::round(sy));
            left=std::min(left,x[i]);right=std::max(right,x[i]);
            top=std::min(top,y[i]);bottom=std::max(bottom,y[i]);
        }
        unsigned corners[2]{};
        for (unsigned i=0;i<6;i++) {
            if ((x[i]!=left && x[i]!=right) || (y[i]!=top && y[i]!=bottom)) return false;
            corners[i/3]|=1u<<((x[i]==right)+2*(y[i]==bottom));
        }
        unsigned common=corners[0]&corners[1];
        if ((corners[0]|corners[1])!=15 || (common!=6 && common!=9) ||
            __builtin_popcount(corners[0])!=3 || __builtin_popcount(corners[1])!=3) return false;
        left=std::max(left,unsigned(clip.x));right=std::min(right,unsigned(clip.x+clip.width));
        top=std::max(top,unsigned(clip.y));bottom=std::min(bottom,unsigned(clip.y+clip.height));
        if (left>=right || top>=bottom) return false;
        replacement={left,top,right-left,bottom-top};
        // Keep the encoder's actual scissor intact for later draws.
        why(Why::Ordered);
        return true;
    }
    bool group(MTLPrimitiveType type,NSUInteger first,NSUInteger count,XcmBuffer *idx,
               MTLIndexType indexType,NSUInteger offset,NSInteger base) {
        if (externalBlocked(idx)) {why(Why::Buffer);return hazard();}
        if (!pipeline || !pipeline->_s29Eligible || pipeline->_s29Formats[slot]!=target->_pixelFormat ||
            (idx && idx==target->_buffer) ||
            (type!=MTLPrimitiveTypeTriangle && type!=MTLPrimitiveTypeTriangleStrip) ||
            (type==MTLPrimitiveTypeTriangle ? (count!=3 && count!=6):(count!=3 && count!=4)) || jobs>=32 ||
            first>0xffffffffu-6 || base<-0xffffffffLL || base>0xffffffffLL) return refused(BadShape);
        if (clip.x>=width || clip.y>=height || !clip.width || !clip.height ||
            clip.width>width-clip.x || clip.height>height-clip.y ||
            (attachments.renderTargetWidth && clip.x+clip.width>attachments.renderTargetWidth) ||
            (attachments.renderTargetHeight && clip.y+clip.height>attachments.renderTargetHeight) ||
            vp.znear!=0 || vp.zfar!=1 || !(vp.originX>=0 && vp.originY>=0 && vp.width>0 && vp.height>0 &&
            vp.width+vp.originX<=width && vp.height+vp.originY<=height)) return refused(BadView);
        // Both AIR stages are side-effect-free, depth/stencil read-only,
        // and visibility queries excluded. Preserve attachment load/store
        // but do not submit or count a zero-mask draw as shader work.
        if (!pipeline->_s29Write) {inactive=true;++diagCounts[Inactive];return true;}
        unsigned variant=0;
        for (unsigned i=0;i<2;i++) {
            auto &test=pipeline->_s29Test[i];
            if (!test.bytes) continue;
            auto &src=(i ? fragment:vertex)[test.slot];
            unsigned value=0;
            if (externalBlocked(src.buffer) || (target->_buffer && src.buffer==target->_buffer) ||
                !src.read(test.offset,&value,test.bytes)) return hazard();
            unsigned arm=test.index(value);
            if (arm>=test.size()) {observe(ExecStat::Missing);return hazard();}
            variant=variant*test.size()+arm;
        }
        const auto &plans=pipeline->_s29Programs[slot];
        auto &ids=pipeline->_s29Test[0];
        unsigned nf=pipeline->_s29Test[1].size(),representative=variant;
        if (ids.indexed)
            while (representative<plans.size() && !plans[representative].valid) representative+=nf;
        if (representative>=plans.size() || !plans[representative].valid) {
            observe(ExecStat::Missing);return hazard();
        }
        const auto &program=plans[representative];
        // Replacing an uncommitted target is for sampled window layers
        // only. Keep framebuffer reads and untextured legacy passes on
        // their original ordered path. Do not infer independence from
        // geometry alone before proving a separate source allocation.
        if (priorTarget && !replacement.width && (!program.sampled || program.readPixel))
            priorTarget=false;
        XcmTexture *tex=nil;
        const PendingImage *sampled=nullptr;
        unsigned sw=1,sh=1,filter=0;
        if (program.sampled) {
            tex=textures[program.texture];
            if (!usable(tex) || allocation(tex)==allocation(target) || tex->_handle==target->_handle ||
                (tex->_buffer && tex->_buffer==target->_buffer) ||
                (tex->_iosurface && target->_iosurface &&
                 IOSurfaceGetID(tex->_iosurface)==IOSurfaceGetID(target->_iosurface))) return refused(Texture);
            for (unsigned i=0;i<8;i++) {
                if (i==slot) continue;
                auto *other=(XcmTexture *)attachments.colorAttachments[i].texture;
                if (other && (allocation(other)==allocation(tex) || other->_handle==tex->_handle))
                    return refused(Texture);
            }
            for (id otherTexture : {attachments.depthAttachment.texture,attachments.stencilAttachment.texture}) {
                auto *other=(XcmTexture *)otherTexture;
                if (other && (allocation(other)==allocation(tex) || other->_handle==tex->_handle))
                    return refused(Texture);
            }
            if (ordered) {
                if (!dependency(tex,0,0,MTLTextureUsageShaderRead,sampled)) {why(Why::Untracked);return hazard();}
                observe(ExecStat::Sample);
            }
            sw=unsigned(tex->_width); sh=unsigned(tex->_height);
            if (program.readPixel) {
                if (sw<width || sh<height || vp.originX || vp.originY ||
                    vp.width!=width || vp.height!=height) return refused(Texture);
                filter=1;
            } else if (program.sampler==31) filter=6;
            else if (program.sampler==32) filter=5;
            else if (program.sampler==33) filter=6;
            else {
                auto *sam=samplers[program.sampler];
                if (![sam isKindOfClass:XcmSampler.class] || !sam->_s29Filter) return refused(Sampler);
                filter=sam->_s29Filter;
            }
        }
        const bool wide=tex && wideFormat(tex->_pixelFormat);
        const bool border=program.sampled && program.sampler==33;
        if ((border || program.redAlpha) && (!tex || wide || program.halfSample)) return refused(Texture);
        if (border) {
            // A transparent one-texel guard band gives bilinear sampling
            // the right contributions on both sides of each original edge.
            sw+=2;sh+=2;
            if (sw>4096 || sh>4096 || sw*sh>2880*1920) return refused(Texture);
        }
        // Nearest UNORM8 -> half -> UNORM8 round-trips every code.
        // Do not remove half rounding before blending or filtering.
        if (program.halfSample && ((filter&3)!=1 || wide || fp16 || pipeline->_blendEnabled ||
            narrow(tex->_pixelFormat) || narrow(target->_pixelFormat))) return refused(Texture);
        if (tex && halfChannels(tex->_pixelFormat) && program.requiresUnorm) return refused(Texture);
        float projection[2][3]{};
        for (unsigned i=0;i<program.rows;i++) for (unsigned j=0;j<3;j++) {
            float &f=projection[i][j];
            if (!read(program.project[i][j],true,0,f) || !(std::abs(f)<=1)) return refused(Fragment);
        }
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
        data[113]=program.sampled && program.sampler==32;
        data[114]=wide && program.sdrMask==7;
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
            if (ids.indexed && id>=ids.size()) {observe(ExecStat::Missing);return refused(Vertex);}
            const auto &input=ids.indexed ? plans[id*nf+variant]:program;
            if (!input.valid || input.lanes!=program.lanes || input.flatHalf!=program.flatHalf ||
                input.varying!=program.varying) {observe(ExecStat::Missing);return refused(Vertex);}
            for (unsigned j=0;j<input.inputs;j++) if (!read(input.v[j],false,id,v[j])) return refused(Vertex);
            for (unsigned j=0;j<input.lanes;j++) if (!read(input.vary[j],false,id,v[4+j])) return refused(Vertex);
            // Layer interpolates in float. Only flat half colors have
            // identical rounding at every fragment on both devices.
            if (program.flatHalf && i) for (unsigned j=0;j<program.lanes;j++)
                if (v[4+j]!=data[36+j]) return refused(Vertex);
            if (program.rows) {
                float r=v[4],g=v[5],b=v[6];
                if (!(r>=0 && r<=1 && g>=0 && g<=1 && b>=0 && b<=1)) return refused(Vertex);
                for (unsigned j=0;j<program.rows;j++) {
                    auto *k=projection[j];
                    v[4+j]=k[0]*r+k[1]*g+k[2]*b;
                }
            }
            if (program.readPixel) {
                // Restrict reconstruction to the corners of the exact
                // clip square and constant W. No perspective approximation.
                float c[4]{};
                for (unsigned a=0;a<4;a++) for (unsigned b=0;b<4;b++) {
                    float m=data[4*a+b];
                    if (!m) continue;
                    if ((m!=1 && m!=-1) || (v[a]!=1 && v[a]!=-1 && v[a]!=0)) return refused(Texture);
                    c[b]+=m*v[a];
                }
                if (std::abs(c[0])!=1 || std::abs(c[1])!=1 || c[3]!=1) return refused(Texture);
                v[4]=c[0]<0 ? 0.f:float(width)/sw;
                v[5]=c[1]>0 ? 0.f:float(height)/sh;
            }
            if (border) {v[4]+=1;v[5]+=1;}
            if (filter&4) {v[4]/=sw; v[5]/=sh;}
        }
        bool visible=true;
        if (!tests(data,visible)) {++pipeCounts[DepthActive];return false;}
        if (!visible) {inactive=true;return true;}
        auto drawArea=clip;
        if (replacement.width) {
            // In this encoder or a later one, the rest of the private
            // image is undefined. Replay the unpublished encoder if any
            // draw reaches even one pixel outside the known background.
            if (clip.x<replacement.x || clip.y<replacement.y ||
                clip.x+clip.width>replacement.x+replacement.width ||
                clip.y+clip.height>replacement.y+replacement.height) {
                SharedReads::deny(owner,Cost::Geometry);return hazard();
            }
        } else if (priorTarget) {
            if (!overwriteRect(data)) {
                SharedReads::deny(owner,pipeline->_blendEnabled || pipeline->_s29Write!=~0u ?
                                        Cost::NeedsBlend:Cost::Geometry);
                return hazard();
            }
            drawArea=replacement;
        } else if (blindLoad && !jobs) {
            // Prove two triangles spanning the exact clip square with
            // one common diagonal. Restrict the transform to signed unit
            // coefficients so host and IR3 evaluation are both exact.
            if (pipeline->_blendEnabled || fp16 || pipeline->_s29Write!=~0u ||
                vp.originX || vp.originY || vp.width!=width || vp.height!=height ||
                clip.x || clip.y || clip.width!=width || clip.height!=height) return hazard();
            unsigned corners[2]{};
            for (unsigned i=0;i<6;i++) {
                auto *v=data+32+i*8;
                float c[4]{};
                for (unsigned j=0;j<4;j++) for (unsigned k=0;k<4;k++) {
                    float m=data[4*j+k];
                    if (!m) continue;
                    if ((m!=1 && m!=-1) || (v[j]!=1 && v[j]!=-1 && v[j]!=0)) return hazard();
                    c[k]+=v[j]*m;
                }
                if ((c[0]!=1 && c[0]!=-1) || (c[1]!=1 && c[1]!=-1) || c[2]!=0 || c[3]!=1)
                    return hazard();
                corners[i/3]|=1u<<((c[0]>0)+2*(c[1]>0));
            }
            unsigned common=corners[0]&corners[1];
            if ((corners[0]|corners[1])!=15 || (common!=6 && common!=9)) return hazard();
            why(Why::Ordered);
        }
        if (plans.size()>1) observe(ExecStat::Arm);
        ++diagCounts[Fetch];
        if (idx) ++diagCounts[Indexed];
        for (unsigned j=0;j<program.steps;j++) {
            data[28+j]=program.satMask[j] || (program.saturate && j+1==program.steps) ? 2:1;
            for (unsigned c=0;c<4;c++) {
                auto m=program.mul[j][c],a=program.add[j][c];
                if (!read(m.kind ? m:air::number(1),true,0,data[80+8*j+c]) ||
                    !read(a.kind ? a:air::number(0),true,0,data[84+8*j+c])) return refused(Fragment);
                if (a.negative) data[84+8*j+c]=-data[84+8*j+c];
            }
        }
        // A submission never exceeds the private 22 MiB staging window.
        // FP16 keeps full precision. Shift the viewport and intersect the
        // scissor independently for each 960-row render target. No band
        // becomes visible before the last fence of the entire pass.
        const size_t rows=fp16 ? 960:1920,texels=sw*sh*(wide ? 2:1);
        // Scissors are integral and already bounded by the attachment.
        // Translate the viewport with the stripe, as for the second FP16
        // band. Do not round a geometry bound or trim source texels.
        packet.resize(1024+texels+pitch*std::min(rows,size_t(drawArea.height))/4);
        memset(packet.data(),0,4096);
        if (tex) {
            Timed timer{owner->_s30Cost,Cost::Read};
            auto *src=packet.data()+1024;
            if (!textureRead(tex,src+(border ? sw+1:0),sw*(wide ? 8:4),true,sampled,0,0,ordered ? owner:nil))
                return refused(Readback);
            if (border) {
                memset(src,0,sw*4);
                memset(src+(sh-1)*sw,0,sw*4);
                for (unsigned y=1;y<sh-1;y++) src[y*sw]=src[y*sw+sw-1]=0;
            }
            if (program.redAlpha) {
                // Repack once during upload. Layer.fs still filters the
                // source mask and executes blending at destination pixels.
                audit(Audit::Convert);
                unsigned shift=redFirst(tex->_pixelFormat) ? 0:16;
                for (size_t i=0;i<texels;i++) src[i]=(src[i]>>shift)<<24;
            }
        }
        const size_t bottom=drawArea.y+drawArea.height;
        for (size_t top=drawArea.y;top<bottom;top+=rows) {
            size_t h=std::min(rows,bottom-top);
            if (jobs>=32) return refused(BadShape);
            data[17]=vp.height/rows;
            data[19]=1-(2*(vp.originY-double(top))+vp.height)/rows;
            data[21]=0;
            data[23]=h;
            size_t bytes=pitch*h;
            packet.resize(1024+texels+bytes/4);
            memcpy(packet.data(),data,sizeof(data));
            auto *before=packet.data()+1024+texels,*result=image.data()+top*(pitch/4);
            memcpy(before,result,bytes);
            uint64_t input[]={bytes/11520,sw,sh,uint64_t((wide ? 4:0)|(fp16 ? 2:0)|(pipeline->_blendEnabled ? 1:0))};
            size_t received=bytes;
            auto submitted=Cost::now();
            auto rc=IOConnectCallMethod(channel.load(),21,input,4,packet.data(),packet.size()*4,
                                        nullptr,nullptr,result,&received);
            owner->_s30Cost.add(Cost::Gpu,Cost::now()-submitted);
            if (rc!=KERN_SUCCESS || received!=bytes) {++airCounts[5];return false;}
            unsigned mask=slot ? (fp16 ? unsigned(MTLColorWriteMaskAll):~0u):pipeline->_s29Write;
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
    // Match SnapMetal's explicit source pitch. Copy the packed rows
    // only, with a 256-byte aligned stride independent of the IB pitch.
    // The staging buffer remains alive through XCM completion. A queued
    // store does not count as a published shader until that callback.
    bool upload(XcmCommandBuffer *cb) {
        auto f=target->_pixelFormat;
        const bool patch=replacement.width!=0;
        const MTLScissorRect area=patch ? replacement:MTLScissorRect{0,0,width,height};
        size_t bytes=area.width*(narrow(f) ?: (2*halfChannels(f) ?: 4));
        size_t row=(bytes+255)&~size_t(255),size=row*area.height;
        if (patch && ((!restored && !priorTarget) || !jobs || !replacesPrior() ||
            area.x+area.width>width || area.y+area.height>height)) return false;
        constexpr unsigned cap=48*1024*1024;
        if (!cb->_handle || !cb->_s29Draining || bytes>pitch || !bytes ||
            cb->_s29OrderedBytes>cap || size>cap-cb->_s29OrderedBytes) {
            track(OutStat::Cap);return false;
        }
        auto *h=xm2v_buffer_new(xcmDeviceHandle(),size,MTLResourceStorageModeShared,nullptr);
        if (!h) {track(OutStat::Alloc);return false;}
        XcmBuffer *tmp=[[XcmBuffer alloc] initWithHandle:h device:cb->_device options:MTLResourceStorageModeShared];
        auto *dst=tmp ? (uint8_t *)xm2v_buffer_contents(h):nullptr;
        if (!dst) {track(OutStat::Alloc);return false;}
        for (size_t y=0;y<area.height;y++)
            memcpy(dst+y*row,(const uint8_t *)image.data()+(y+area.y)*pitch+area.x*4,bytes);
        auto *enc=xm2v_blit_encoder_new(cb->_handle);
        if (!enc) {track(OutStat::Encode);return false;}
        [cb retainResource:tmp];
        [cb retainResource:target];
        cb->_s29OrderedBytes+=unsigned(size);
        bool ok=xm2v_blit_encoder_copy_buffer_to_texture(enc,h,0,row,size,
                  area.width,area.height,1,target->_handle,slice,level,area.x,area.y,0,0);
        bool ended=xm2v_blit_encoder_end(enc);
        if (!ok) track(OutStat::Encode);
        if (!ended) track(OutStat::End);
        if (!ok || !ended) return false;
        rememberWrite(cb,target,level,slice);
        audit(Audit::Bridge);
        cb->_s29OrderedJobs+=jobs;
        if (ordered) cb->_s29MixedJobs+=jobs;
        track(OutStat::Queued,jobs);
        // Only private, non-aliased texture writes preserve prior buffer
        // visibility. Even then, do not speculate on other texture reads.
        bool safe=(!ordered || prior->buffersSafe) && privateStorage(target) &&
                  !allocation(target)->_iosurface && !allocation(target)->_buffer;
        *prior={target,tmp,0,row,safe,level,slice};
        if (patch) {
            prior->region=area;
            cb->_s30Cost.fields[Cost::Denied]|=restored ? Cost::PatchLoad:Cost::PatchQueued;
        }
        return true;
    }
    bool publish(XcmCommandBuffer *cb) {
        Timed timer{cb->_s30Cost,Cost::Upload};
        if ((!jobs && (!inactive || blindLoad)) || (!slot && !clearAux(cb))) return false;
        audit(Audit::CpuWrite);
        cb->_s30Routes|=16;
        if (narrow(target->_pixelFormat) || (fp16 && target->_pixelFormat!=MTLPixelFormatRGBA16Float))
            audit(Audit::Convert);
        if (fp16 && target->_pixelFormat!=MTLPixelFormatRGBA16Float) {
            for (size_t y=0;y<height;y++)
                if (!packWide(target->_pixelFormat,(uint8_t *)image.data()+y*pitch,width)) return false;
        }
        if (unsigned n=narrow(target->_pixelFormat)) {
            for (size_t y=0;y<height;y++) {
                auto *row=image.data()+y*(pitch/4);
                for (size_t x=0;x<width;x++) {
                    unsigned pixel=row[x];
                    memcpy((unsigned char *)row+x*n,&pixel,n);
                }
            }
            ++routeCounts[Packed8];
        }
        bool priv=privateStorage(target);
        track(OutStat::Dest);
        track(priv ? OutStat::Private:OutStat::Shared);
        if (target->_iosurface) track(OutStat::Surface);
        bool sub=level || slice || target->_mipLevels>1 || target->_textureType==MTLTextureType2DArray;
        bool queued=ordered || priv || sub || colors!=1;
        if (!queued && !xm2v_texture_replace_region(target->_handle,0,0,0,width,height,
                                                    1,0,0,image.data(),pitch,extent)) {
            track(OutStat::DirectFail);
            auto *err=xm2v_last_error();
            if (err && strstr(err,"CpuAccessPrivate")) track(OutStat::Denied);
            queued=true;
        }
        if (queued) {
            if (!upload(cb)) return false;
            if (sub) observe(ExecStat::Stored,jobs);
        } else {
            track(OutStat::Direct,jobs);
            airCounts[6].fetch_add(jobs);
        }
        if (target->_iosurface) {
            [cb markDirtyIOSurfaceTexture:target];
            if (jobs && width==2880 && height==1920 &&
                (target->_pixelFormat==MTLPixelFormatBGRA8Unorm || target->_pixelFormat==MTLPixelFormatBGRA8Unorm_sRGB))
                encoded(cb,IOSurfaceGetID(target->_iosurface),kinds);
        }
        return true;
    }
};
typedef bool (^Action)(Batch *,id<MTLRenderCommandEncoder>);
} // namespace surface29

// Save typed operations, not borrowed client pointers. Unsupported state
// immediately replays the prefix into XCM. A failed draw discards the entire
// unpublished batch and replays it once, in the original order.
@interface S29Layer : S29Render {
@public
    NSMutableArray *ops;
    BOOL replayOnly;
    unsigned firstReject;
    unsigned colorSlots;
}
- (BOOL)executeOrdered:(BOOL)ordered prior:(surface29::PendingImage *)prior;
@end
@implementation S29Layer
- (id<MTLRenderCommandEncoder>)legacy {
    if (!original && ops.count) {
        ++surface29::airCounts[7];
        BOOL end=ended;
        ended=NO;
        id<MTLRenderCommandEncoder> enc=[super legacy];
        for (surface29::Action action in ops) action(nullptr,enc);
        [ops removeAllObjects];
        if (end) [enc endEncoding];
        ended=end;
        return enc;
    }
    return [super legacy];
}
- (void)record:(surface29::Action)action {
    if (original || state || ended || ops.count>=256) action(nullptr,[self legacy]);
    else [ops addObject:[action copy]];
}
- (BOOL)executeOrdered:(BOOL)ordered prior:(surface29::PendingImage *)prior {
    unsigned check=0;
    if (!ended || original || !surface29::candidate(pass,&check)) {
        if (check) cb->_s30Cost.first(surface29::Cost::Attachment,0,check);
        ++surface29::airCounts[27];return NO;
    }
    if (replayOnly) return NO; // avoid a full-frame read for a rejected PSO
    using namespace surface29;
    unsigned mask=colorSlots ?: 1;
    std::unique_ptr<Batch> images[3];
    if (mask!=1) {
        // A failed second store must be replayable without a prior LOAD.
        // Finish every private draw before encoding any visible write.
        auto *main=pass.colorAttachments[0];
        auto w=extentAt(main.texture.width,main.level),h=extentAt(main.texture.height,main.level);
        size_t bytes=0;
        for (unsigned i=0;i<3;i++) if (mask&(1u<<i)) {
            auto *a=pass.colorAttachments[i];
            auto *t=(XcmTexture *)a.texture;
            if (!usable(t,true,a.level,a.slice) || a.loadAction!=MTLLoadActionClear ||
                a.storeAction!=MTLStoreActionStore || extentAt(t->_width,a.level)!=w ||
                extentAt(t->_height,a.level)!=h || t->_iosurface || t->_buffer) return NO;
            bytes+=h*(wideFormat(t->_pixelFormat) ? 23040:11520);
        }
        if (bytes+cb->_s29OrderedBytes>48*1024*1024) return NO;
        countPass(PassStat::SplitDraw);
    }
    for (unsigned i=0;i<3;i++) if (mask&(1u<<i)) {
        images[i]=std::make_unique<Batch>();
        auto &batch=*images[i];
        batch.owner=cb;
        batch.ordered=ordered;
        batch.prior=prior;
        batch.slot=i;batch.colors=mask;
        if (!batch.setup(pass)) {++airCounts[22];return NO;}
        for (Action action in ops) if (!action(&batch,nil)) {
            ++airCounts[4];return NO;
        }
    }
    for (auto &image:images) if (image && !image->shared.valid(cb)) {
        track(OutStat::Discard,image->jobs);
        return NO;
    }
    for (auto &image:images) if (image && !image->publish(cb)) {
        track(OutStat::Discard,image->jobs);
        ++airCounts[23];return NO;
    }
    uint64_t touched[4]{};
    unsigned count=0,executed=0;
    for (auto &image:images) if (image) {
        count=std::max(count,image->originals);
        for (unsigned j=0;j<4;j++) touched[j]|=image->visible[j];
    }
    for (auto bits:touched) executed+=__builtin_popcountll(bits);
    if (executed) {
        cb->_s30Routes|=1;
        cb->_s30Originals+=executed;
        audit(Audit::Offered,executed);
    }
    if (count>executed) audit(Audit::NoPixels,count-executed);
    if (mask!=1) {
        cb->_s29Blocked=YES;
        countPass(PassStat::SplitOK);
        countPass(PassStat::AuxOutput,(mask==7 ? 2:1));
    }
    return YES;
}
- (void)setRenderPipelineState:(id<MTLRenderPipelineState>)p {
    XcmRenderPipeline *r=(XcmRenderPipeline *)p;
    if (![r isKindOfClass:XcmRenderPipeline.class] || !r->_s29Eligible) {
        ++surface29::airCounts[29];
        ++surface29::diagCounts[surface29::Unsupported];
        if (!ops.count && surface29::simple(pass) && [r isKindOfClass:XcmRenderPipeline.class] &&
            r->_s29Triangle) [super setRenderPipelineState:p];
        else {
            replayOnly=YES;
            if (!firstReject && [r isKindOfClass:XcmRenderPipeline.class]) firstReject=r->_s30Reject;
            [self record:^bool(surface29::Batch *,id<MTLRenderCommandEncoder> e) {
                [e setRenderPipelineState:p];return false;
            }];
        }
        return;
    }
    if (colorSlots && r->_s29Colors!=colorSlots) {
        replayOnly=YES;
        cb->_s30Cost.first(surface29::Cost::MixedSlots);
    }
    colorSlots=r->_s29Colors;
    [self record:^bool(surface29::Batch *b,id<MTLRenderCommandEncoder> e) {
        if (b) b->pipeline=r;
        else [e setRenderPipelineState:p];
        return true;
    }];
}
#define S29_BIND(STAGE,FIELD) \
- (void)set##STAGE##Buffer:(id<MTLBuffer>)buf offset:(NSUInteger)off atIndex:(NSUInteger)i { \
    if (i>=31) {[[self legacy] set##STAGE##Buffer:buf offset:off atIndex:i];return;} \
    [self record:^bool(surface29::Batch *b,id<MTLRenderCommandEncoder> e) { \
        if (b) b->FIELD[i]={(XcmBuffer *)buf,nil,off}; \
        else [e set##STAGE##Buffer:buf offset:off atIndex:i];return true; \
    }]; \
} \
- (void)set##STAGE##Bytes:(const void *)v length:(NSUInteger)n atIndex:(NSUInteger)i { \
    if (!v || !n || n>4096 || i>=31) {[[self legacy] set##STAGE##Bytes:v length:n atIndex:i];return;} \
    NSData *data=[NSData dataWithBytes:v length:n]; \
    [self record:^bool(surface29::Batch *b,id<MTLRenderCommandEncoder> e) { \
        if (b) b->FIELD[i]={nil,data,0}; \
        else [e set##STAGE##Bytes:data.bytes length:data.length atIndex:i];return true; \
    }]; \
} \
- (void)set##STAGE##BufferOffset:(NSUInteger)off atIndex:(NSUInteger)i { \
    [self record:^bool(surface29::Batch *b,id<MTLRenderCommandEncoder> e) { \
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
S29_BIND(Vertex,vertex)
S29_BIND(Fragment,fragment)
#undef S29_BIND
- (void)setFragmentTexture:(id<MTLTexture>)t atIndex:(NSUInteger)i {
    [self record:^bool(surface29::Batch *b,id<MTLRenderCommandEncoder> e) {
        if (b) {if (i>=31) return false;b->textures[i]=(XcmTexture *)t;}
        else [e setFragmentTexture:t atIndex:i];return true;
    }];
}
- (void)setFragmentSamplerState:(id<MTLSamplerState>)s atIndex:(NSUInteger)i {
    [self record:^bool(surface29::Batch *b,id<MTLRenderCommandEncoder> e) {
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
#define S29_STATE(SEL,TYPE,OK) \
- (void)SEL:(TYPE)value { \
    if (!(OK)) {[[self legacy] SEL:value];return;} \
    [self record:^bool(surface29::Batch *b,id<MTLRenderCommandEncoder> e) { \
        if (!b) [e SEL:value];return true; \
    }]; \
}
S29_STATE(setCullMode,MTLCullMode,value==MTLCullModeNone)
S29_STATE(setTriangleFillMode,MTLTriangleFillMode,value==MTLTriangleFillModeFill)
S29_STATE(setFrontFacingWinding,MTLWinding,value==MTLWindingClockwise || value==MTLWindingCounterClockwise)
- (void)setStencilReferenceValue:(uint32_t)value {
    [self record:^bool(surface29::Batch *b,id<MTLRenderCommandEncoder> e) {
        if (b) b->frontRef=b->backRef=value;
        else [e setStencilReferenceValue:value];
        return true;
    }];
}
- (void)setStencilFrontReferenceValue:(uint32_t)front backReferenceValue:(uint32_t)back {
    [self record:^bool(surface29::Batch *b,id<MTLRenderCommandEncoder> e) {
        if (b) {b->frontRef=front;b->backRef=back;}
        else [e setStencilFrontReferenceValue:front backReferenceValue:back];
        return true;
    }];
}
#undef S29_STATE
- (void)setDepthStencilState:(id<MTLDepthStencilState>)value {
    XcmDepthStencil *ds=(XcmDepthStencil *)value;
    if (ds && (![ds isKindOfClass:XcmDepthStencil.class] || !ds->_s29Depth)) {
        ++surface29::pipeCounts[surface29::DepthActive];
        [[self legacy] setDepthStencilState:value];return;
    }
    [self record:^bool(surface29::Batch *b,id<MTLRenderCommandEncoder> e) {
        if (b) b->depthState=ds && !ds->_s29Neutral ? ds->_s29Depth:nil;
        else [e setDepthStencilState:value];
        return true;
    }];
}
// The reviewed replace/source-over states do not use blend constants.
// Record the value because an unsupported PSO may still replay this pass.
- (void)setBlendColorRed:(float)r green:(float)g blue:(float)blue alpha:(float)a {
    [self record:^bool(surface29::Batch *b,id<MTLRenderCommandEncoder> e) {
        if (!b) [e setBlendColorRed:r green:g blue:blue alpha:a];
        return true;
    }];
}
- (void)setColorStoreAction:(MTLStoreAction)action atIndex:(NSUInteger)index {
    // Only settle slot zero of a deferred pass. Replay will also see
    // the resolved action if a later binding is unsupported.
    if (!index && !original && !state && !ended &&
        pass.colorAttachments[0].storeAction==MTLStoreActionUnknown &&
        action==MTLStoreActionStore) {
        pass.colorAttachments[0].storeAction=action;
        return;
    }
    [[self legacy] setColorStoreAction:action atIndex:index];
}
- (void)setViewport:(MTLViewport)vp {
    [self record:^bool(surface29::Batch *b,id<MTLRenderCommandEncoder> e) {
        if (b) b->vp=vp;else [e setViewport:vp];return true;
    }];
}
- (void)setScissorRect:(MTLScissorRect)clip {
    [self record:^bool(surface29::Batch *b,id<MTLRenderCommandEncoder> e) {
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
    [self record:^bool(surface29::Batch *b,id<MTLRenderCommandEncoder> e) {
        if (b && (i!=1 || b0)) return surface29::refused(surface29::Instance);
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
    [self record:^bool(surface29::Batch *b,id<MTLRenderCommandEncoder> e) {
        if (b && (i!=1 || b0)) return surface29::refused(surface29::Instance);
        if (b) return ib && (it==MTLIndexTypeUInt16 || it==MTLIndexTypeUInt32) &&
            b->draw(t,0,n,(XcmBuffer *)ib,it,off,base);
        [e drawIndexedPrimitives:t indexCount:n indexType:it indexBuffer:ib indexBufferOffset:off
                   instanceCount:i baseVertex:base baseInstance:b0];return true;
    }];
}
@end
