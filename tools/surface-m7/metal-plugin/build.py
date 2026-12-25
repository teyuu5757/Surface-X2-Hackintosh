#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Build a local, side-by-side xnulinux plug-in, leaving the installed CPU bundle intact."""
import argparse
import hashlib
from pathlib import Path
import plistlib
import subprocess as sp
import tempfile

REV = "4dd4027498bb24ceaf84b9903b94004a89b9d973"
NAME = "SurfaceMetalR23"
HERE = Path(__file__).resolve().parent


def encoders(src):
    """Pin the intercepted Objective-C entry points to the reviewed upstream revision."""
    def change(a, b, count=1):
        nonlocal src
        if src.count(a) != count:
            raise ValueError("unexpected encoder entry " + a[:50])
        src = src.replace(a, b)

    change('@interface XcmRenderPipeline :', '#include "SurfaceAIR.h"\n@interface XcmRenderPipeline :')
    change('    Xm2vDepthStencil *_handle;', '    Xm2vDepthStencil *_handle;\n    BOOL _s23Neutral;')
    change('    return ds ? [[XcmDepthStencil alloc] initWithHandle:ds device:self] : nil;',
           """    if (!ds) return nil;
    XcmDepthStencil *state=[[XcmDepthStencil alloc] initWithHandle:ds device:self];
    auto inert=[](MTLStencilDescriptor *s) {
        return !s || (s.stencilCompareFunction==MTLCompareFunctionAlways &&
            (!s.writeMask || (s.stencilFailureOperation==MTLStencilOperationKeep &&
                s.depthFailureOperation==MTLStencilOperationKeep &&
                s.depthStencilPassOperation==MTLStencilOperationKeep)));
    };
    if (state) state->_s23Neutral=desc && !desc.depthWriteEnabled &&
        desc.depthCompareFunction==MTLCompareFunctionAlways &&
        inert(desc.frontFaceStencil) && inert(desc.backFaceStencil);
    return state;""")
    change('    Xm2vSampler *_handle;' , '    Xm2vSampler *_handle;\n    unsigned _s23Filter;')
    change('    return s ? [[XcmSampler alloc] initWithHandle:s device:self] : nil;',
           """    XcmSampler *sam=s ? [[XcmSampler alloc] initWithHandle:s device:self] : nil;
    if (sam && desc.sAddressMode==MTLSamplerAddressModeClampToEdge &&
        desc.tAddressMode==MTLSamplerAddressModeClampToEdge && desc.minFilter==desc.magFilter &&
        desc.mipFilter==MTLSamplerMipFilterNotMipmapped && desc.maxAnisotropy==1 &&
        desc.compareFunction==MTLCompareFunctionNever)
        sam->_s23Filter=(desc.magFilter==MTLSamplerMinMagFilterLinear ? 2:1) |
            (desc.normalizedCoordinates ? 0:4);
    return sam;""")
    change('    void *directPfn = directDylib.empty() ? nullptr : xcmLoadDirectDriver(directDylib);',
           """    void *directPfn = directDylib.empty() ? nullptr : xcmLoadDirectDriver(directDylib);
    surface23::loadReader(lvpDylib.c_str());""")
    change('@interface XcmComputeEncoder :', """namespace surface23 {
    static std::atomic<unsigned> statistics[10]{},detail[10]{},airCounts[32]{},pipeCounts[16]{},routeCounts[32]{};
    enum RouteStat {Thin,Fat,Wrapped,NoData,NoAir,BadLib,NoEntry,WrongStage,Duplicate,BadRange,
                    BadHash,BadBC,VS,FS,HalfPS,NarrowPS,BadTarget,BadShape,BadView,Texture,Sampler,
                    Matrix,Indices,Vertex,Fragment,Readback,Mixed,Instance,BadAttr,Source,Packed8};
    static bool refused(RouteStat reason) {++routeCounts[reason];return false;}
    enum PipeStat {NoFragment,DepthFormat,ExtraFormat,Masked,SRGB,FloatTarget,OtherFormat,
                   DepthActive,ExtraActive,BadAttachment,Loaded,Replayed,Queued,QueueOK,Pending,Partial};
    // Keep the render pass associated with its command buffer and color
    // target. No shader bytes, resource IDs or pixel data go into the log.
    static void encoded(XcmCommandBuffer *cb, unsigned sid, unsigned kind) {
        if (!cb || !sid) return;
        if (cb->_s23Surface && cb->_s23Surface!=sid) cb->_s23Multiple=YES;
        cb->_s23Surface=sid;
        cb->_s23Kinds|=kind;
    }
}
@interface XcmComputeEncoder :""")
    change('    Xm2vRenderEncoder *_handle;', '    Xm2vRenderEncoder *_handle;\n    unsigned _s23Target;')
    change('    return eh ? (id<MTLRenderCommandEncoder>)[[XcmRenderEncoder alloc] initWithHandle:eh device:_device commandBuffer:self] : nil;',
           '''    if (!eh) return nil;
    XcmRenderEncoder *enc=[[XcmRenderEncoder alloc] initWithHandle:eh device:_device commandBuffer:self];
    auto *att=desc.colorAttachments[0];
    XcmTexture *target=(XcmTexture *)att.texture;
    if (enc && [target isKindOfClass:XcmTexture.class] && target->_iosurface &&
        !target->_iosurfacePlane && !att.level && !att.slice && !att.depthPlane &&
        att.storeAction==MTLStoreActionStore && target->_width==2880 && target->_height==1920)
        enc->_s23Target=IOSurfaceGetID(target->_iosurface);
    return (id<MTLRenderCommandEncoder>)enc;''')
    change('        if (!ok) fprintf(stderr, "XCM drawPrimitives FAILED:',
           '''        if (ok && vertexCount && instanceCount) surface23::encoded(_cmdBuf,_s23Target,1);
        if (!ok) fprintf(stderr, "XCM drawPrimitives FAILED:''')
    change('    if (!ok) fprintf(stderr, "XCM drawIndexedPrimitives FAILED:',
           '''    if (ok && indexCount && instanceCount)
        surface23::encoded(_cmdBuf,_s23Target,2u |
            (primitiveType==MTLPrimitiveTypeTriangle && indexCount==6 && instanceCount==1 ? 4u:0u));
    if (!ok) fprintf(stderr, "XCM drawIndexedPrimitives FAILED:''')
    change('        bool ok = xm2v_render_encoder_draw_primitives(',
           '        ++surface23::statistics[7];\n        bool ok = xm2v_render_encoder_draw_primitives(')
    change('    bool ok = xm2v_render_encoder_draw_indexed_primitives(',
           '    ++surface23::statistics[8];\n    bool ok = xm2v_render_encoder_draw_indexed_primitives(')
    change('            [tex syncToIOSurface];',
           '''            [tex syncToIOSurface];
            if (self.status==MTLCommandBufferStatusCompleted)
                surface23::stored(tex,_s23Multiple ? 0:_s23Surface,_s23Kinds);''')
    change('    Xm2vRenderEncoder *eh = xm2v_render_encoder_new(_handle, &rd);',
           """    if (surface23::attachment(self,desc)) {
        ++_s23Loads;
        rd.color_attachments[0].at.load_action=MTLLoadActionLoad;
    }
    Xm2vRenderEncoder *eh = xm2v_render_encoder_new(_handle, &rd);""")
    change('    BOOL _committed;', """    BOOL _committed;
    BOOL _s23Mixed,_s23Draining;
    BOOL _s23Multiple;
    unsigned _s23Surface,_s23Kinds;
    unsigned _s23Loads;
    id _s23Render;
    NSMutableArray *_s23Prior;
    BOOL _s23First;
    NSMutableArray *_s23Ops;
    Xm2vBlitEncoder *_s23Held;""")
    change('    NSData *_metallibData;', '    NSData *_metallibData;\n    BOOL _s23Source;')
    change('    Xm2vRenderPipeline *_handle;', '    Xm2vRenderPipeline *_handle;\n    BOOL _s23Triangle,_s23Eligible;\n    surface23::air::Plan _s23Program;\n    MTLVertexDescriptor *_s23Layout;\n    MTLPixelFormat _s23Format;\n    unsigned _s23Write;')
    change('    return xcmDev_newLibraryFromNSData(self, metallib, "source", error);',
           """    id lib=xcmDev_newLibraryFromNSData(self, metallib, "source", error);
    if (!options && [lib isKindOfClass:XcmLibrary.class] && [source isEqual:surface23::source()])
        ((XcmLibrary *)lib)->_s23Source=YES;
    return lib;""")
    change('    if (rp) {\n        rp->_vName', """    if (rp) {
        rp->_s23Triangle=surface23::pipeline(desc);
        if (!rp->_s23Triangle) rp->_s23Eligible=surface23::lower(desc,rp);
        rp->_vName""")
    change('- (id<MTLRenderCommandEncoder>)renderCommandEncoderWithDescriptor:(MTLRenderPassDescriptor *)desc {',
           """- (id<MTLRenderCommandEncoder>)renderCommandEncoderWithDescriptor:(MTLRenderPassDescriptor *)desc {
    S23Layer *prior=_s23Render;
    bool available=_handle && !_s23Mixed && !_s23Held &&
                   (!prior || (prior->ended && !prior->original && _s23Prior.count<7));
    if (available && (surface23::simple(desc) || surface23::candidate(desc))) {
        S23Layer *encoder=[S23Layer new];
        encoder->ops=[NSMutableArray array];\n        encoder->cb=self;
        encoder->pass=[desc copy];
        if (prior) {
            if (!_s23Prior) _s23Prior=[NSMutableArray array];
            [_s23Prior addObject:prior];
            ++surface23::pipeCounts[surface23::Queued];
        }
        _s23Render=encoder;
        [self retainResource:desc.colorAttachments[0].texture];
        return (id<MTLRenderCommandEncoder>)encoder;
    }
    if (surface23::active.load()) {
        ++surface23::airCounts[available ? 27:28];
        if (available) ++surface23::pipeCounts[surface23::BadAttachment];
        else if (_s23Mixed) ++surface23::routeCounts[surface23::Mixed];
    }
    return [self s23Legacy:desc];
}
- (id<MTLRenderCommandEncoder>)s23Legacy:(MTLRenderPassDescriptor *)desc {""")
    change('        _committed = YES;', """        _committed = YES;
        if (_handle) {
            _s23First=surface23::pending.fetch_add(1)==0;
            _s23Draining=YES;
            @try {surface23::drain(self,_s23First || surface23::drawProbe);}
            @finally {_s23Draining=NO;}
        }""")
    change('@interface XcmBlitEncoder :', '#include "SurfaceBlit.h"\n#include "SurfaceRender.h"\n@interface XcmBlitEncoder :')
    start, end = src.index('@implementation XcmBlitEncoder'), src.index('/* ======================== CommandBuffer & Queue')
    blit = src[start:end]
    lines = blit.splitlines(keepends=True)
    edited = []
    seen = 0
    for line in lines:
        if line.lstrip().startswith("xm2v_blit_encoder_"):
            seen += 1
            if "copy_buffer_to_buffer(" in line:
                edited.append("    if (surface23::append(_cmdBuf,(XcmBuffer *)src,srcOff,(XcmBuffer *)dst,dstOff,size,0)) return;\n")
            elif "fill_buffer(" in line:
                edited.append("    if (surface23::append(_cmdBuf,nil,0,(XcmBuffer *)buffer,range.location,range.length,value)) return;\n")
            elif "synchronize_buffer(" in line or "synchronize_texture(" in line:
                # Preserve the unbraced if/else chain.
                if "synchronize_buffer(" in line:
                    edited.insert(-1, "    surface23::other(_cmdBuf,_handle);\n")
                edited.append(line)
                continue
            edited.append("    surface23::other(_cmdBuf,_handle);\n")
        edited.append(line)
    if seen != 17:
        raise ValueError("unexpected blit command count")
    change(blit, ''.join(edited))
    change('    if (_handle) { xm2v_blit_encoder_end(_handle); _handle = nullptr; }\n    [_retained',
           '''    if (_handle && _cmdBuf->_s23Ops.count) {
        _cmdBuf->_s23Held=_handle;
        _handle=nullptr;
    }
    if (_handle) { xm2v_blit_encoder_end(_handle); _handle = nullptr; }
    [_retained''')
    change('if (_handle) { xm2v_command_buffer_release(_handle);',
           'if (_s23Held) xm2v_blit_encoder_end(_s23Held); if (_handle) { xm2v_command_buffer_release(_handle);')
    change('    Xm2vBlitEncoder *eh = xm2v_blit_encoder_new(_handle);',
           '''    if (_s23Held || _s23Render) surface23::finish(self,nullptr,false);
    Xm2vBlitEncoder *eh = xm2v_blit_encoder_new(_handle);''')
    change('    Xm2vComputeEncoder *eh = xm2v_compute_encoder_new(_handle);',
           '''    surface23::finish(self,nullptr,false);
    ++surface23::computing;
    Xm2vComputeEncoder *eh = xm2v_compute_encoder_new(_handle);''')
    change('    Xm2vRenderPassDesc rd = {};', '''    surface23::finish(self,nullptr,false);
    ++surface23::rendering;
    Xm2vRenderPassDesc rd = {};''')
    change('    [self retainResource:event];',
           '    surface23::finish(self,nullptr,false);\n    [self retainResource:event];', 3)
    change('        bool ok = xm2v_command_buffer_commit(_handle);',
           '''        bool ok;
        @synchronized(_queue) {
            // Do not pass an outstanding command, event or texture writer.
            // Never wait on another queue from commit().
            surface23::finish(self,nullptr,_s23First || surface23::blitProbe);
            ok = xm2v_command_buffer_commit(_handle);
            if (!needsWait) --surface23::pending;
        }''')
    change('                uint32_t st = xm2v_command_buffer_status(_handle);',
           '''                uint32_t st = xm2v_command_buffer_status(_handle);
                if (wok && st==MTLCommandBufferStatusCompleted && _s23Loads)
                    surface23::detail[9].fetch_add(_s23Loads);
                --surface23::pending;''')
    return src


def overlay(src):
    changes = [
        ('static id xcmDev_newBufferBytes(id self, SEL, const void *pointer, NSUInteger length, MTLResourceOptions opts) {',
         '#include "SurfaceTransfer.h"\n'
         'static id xcmDev_newBufferBytes(id self, SEL, const void *pointer, NSUInteger length, MTLResourceOptions opts) {'),
        ('    Xm2vBuffer *b = xm2v_buffer_new(gXm2vDevice, length, opts, pointer);',
         '    if (id result = surface23::gpuBuffer(self,pointer,length,opts)) return result;\n'
         '    Xm2vBuffer *b = xm2v_buffer_new(gXm2vDevice, length, opts, pointer);'),
        ('    gSingletonDevice = dev;', '    gSingletonDevice = dev;\n    surface23::start(dev,port);'),
        ('    std::string loader = contentsDir.empty()',
         '    if (!contentsDir.empty()) contentsDir += "/../../XnuCpuMetal.bundle/Contents";\n'
         '    std::string loader = contentsDir.empty()'),
    ]
    for old, new in changes:
        if src.count(old) != 1:
            raise ValueError("unexpected xnulinux front end")
        src = src.replace(old, new)
    return encoders(src).replace("XnuCpuMetalDevice", NAME+"Device")


def build(repo, cpu, output):
    if cpu.name != "XnuCpuMetal.bundle" or output.exists():
        raise ValueError("expected CPU bundle and a new directory")
    sp.run(["codesign", "--verify", "--strict", cpu], check=True)
    sdk = Path(sp.check_output(["xcrun", "--show-sdk-path"], text=True).strip())
    bits = cpu / "Contents"
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        p = Path(tmp)
        raw = sp.check_output(["git", "-C", repo, "archive", REV, "gpu/xnu-cpu-metal/src"])
        sp.run(["tar", "-xf", "-", "-C", p], input=raw, check=True)
        src = p / "gpu/xnu-cpu-metal/src"
        frontend = src / "xnu-cpu-metal-bundle/XnuCpuMetalPlugin.mm"
        frontend.write_text(overlay(frontend.read_text()))
        bundle = p / (NAME+".bundle")
        exe = bundle / ("Contents/MacOS/"+NAME)
        exe.parent.mkdir(parents=True)
        meta = plistlib.loads((bits/"Info.plist").read_bytes())
        meta.update(CFBundleIdentifier="org.surfacedarwin."+NAME, CFBundleExecutable=NAME,
                    CFBundleName=NAME, NSPrincipalClass=NAME+"Device", CFBundlePrincipalClass=NAME+"Device")
        (bundle/"Contents/Info.plist").write_bytes(plistlib.dumps(meta))
        for arch in ("arm64", "arm64e"):
            sp.run(["/usr/bin/clang++", "-arch", arch, "-mmacosx-version-min=27.0", "-bundle",
                    "-O2", "-std=c++20", "-fobjc-arc", "-isysroot", sdk,
                    "-F"+str(sdk/"System/Library/PrivateFrameworks"), "-I", HERE, "-I",
                    src/"xnu-m2v-bridge/include", frontend, "-L", bits/"Frameworks", "-lxnu_m2v",
                    "-Wl,-rpath,@loader_path/../../../XnuCpuMetal.bundle/Contents/Frameworks",
                    "-framework", "Foundation", "-framework", "Metal", "-framework", "IOKit",
                    "-framework", "IOSurface", "-framework", "IOGPU", "-o", p/arch], check=True)
        sp.run(["lipo","-create",p/"arm64",p/"arm64e","-output",exe],check=True)
        sp.run(["codesign","-s","-","--timestamp=none",bundle], check=True)
        sp.run(["codesign","--verify","--strict","--all-architectures",bundle],check=True)
        print(NAME,hashlib.sha256(exe.read_bytes()).hexdigest())
        bundle.rename(output)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    for arg in ("xnulinux", "cpu", "output"):
        ap.add_argument(arg,type=Path)
    opts=ap.parse_args()
    build(opts.xnulinux,opts.cpu,opts.output)
