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
NAME = "SurfaceMetalR20"
HERE = Path(__file__).resolve().parent


def encoders(src):
    """Pin the intercepted Objective-C entry points to the reviewed upstream revision."""
    def change(a, b, count=1):
        nonlocal src
        if src.count(a) != count:
            raise ValueError("unexpected encoder entry " + a[:50])
        src = src.replace(a, b)

    change('@interface XcmRenderPipeline :', '#include "SurfaceAIR.h"\n@interface XcmRenderPipeline :')
    change('    Xm2vSampler *_handle;', '    Xm2vSampler *_handle;\n    unsigned _s20Filter;')
    change('    return s ? [[XcmSampler alloc] initWithHandle:s device:self] : nil;',
           """    XcmSampler *sam=s ? [[XcmSampler alloc] initWithHandle:s device:self] : nil;
    if (sam && desc.sAddressMode==MTLSamplerAddressModeClampToEdge &&
        desc.tAddressMode==MTLSamplerAddressModeClampToEdge && desc.minFilter==desc.magFilter &&
        desc.mipFilter==MTLSamplerMipFilterNotMipmapped && desc.maxAnisotropy==1 &&
        desc.compareFunction==MTLCompareFunctionNever)
        sam->_s20Filter=(desc.magFilter==MTLSamplerMinMagFilterLinear ? 2:1) |
            (desc.normalizedCoordinates ? 0:4);
    return sam;""")
    change('    void *directPfn = directDylib.empty() ? nullptr : xcmLoadDirectDriver(directDylib);',
           """    void *directPfn = directDylib.empty() ? nullptr : xcmLoadDirectDriver(directDylib);
    if (directPfn && directDylib==lvpDylib) surface20::loadReader(lvpDylib.c_str());""")
    change('@interface XcmComputeEncoder :', """namespace surface20 {
    static std::atomic<unsigned> statistics[10]{},detail[10]{},airCounts[8]{};
    // Keep the render pass associated with its command buffer and color
    // target. No shader bytes, resource IDs or pixel data go into the log.
    static void encoded(XcmCommandBuffer *cb, unsigned sid, unsigned kind) {
        if (!cb || !sid) return;
        if (cb->_s20Surface && cb->_s20Surface!=sid) cb->_s20Multiple=YES;
        cb->_s20Surface=sid;
        cb->_s20Kinds|=kind;
    }
}
@interface XcmComputeEncoder :""")
    change('    Xm2vRenderEncoder *_handle;', '    Xm2vRenderEncoder *_handle;\n    unsigned _s20Target;')
    change('    return eh ? (id<MTLRenderCommandEncoder>)[[XcmRenderEncoder alloc] initWithHandle:eh device:_device commandBuffer:self] : nil;',
           '''    if (!eh) return nil;
    XcmRenderEncoder *enc=[[XcmRenderEncoder alloc] initWithHandle:eh device:_device commandBuffer:self];
    auto *att=desc.colorAttachments[0];
    XcmTexture *target=(XcmTexture *)att.texture;
    if (enc && [target isKindOfClass:XcmTexture.class] && target->_iosurface &&
        !target->_iosurfacePlane && !att.level && !att.slice && !att.depthPlane &&
        att.storeAction==MTLStoreActionStore && target->_width==2880 && target->_height==1920)
        enc->_s20Target=IOSurfaceGetID(target->_iosurface);
    return (id<MTLRenderCommandEncoder>)enc;''')
    change('        if (!ok) fprintf(stderr, "XCM drawPrimitives FAILED:',
           '''        if (ok && vertexCount && instanceCount) surface20::encoded(_cmdBuf,_s20Target,1);
        if (!ok) fprintf(stderr, "XCM drawPrimitives FAILED:''')
    change('    if (!ok) fprintf(stderr, "XCM drawIndexedPrimitives FAILED:',
           '''    if (ok && indexCount && instanceCount)
        surface20::encoded(_cmdBuf,_s20Target,2u |
            (primitiveType==MTLPrimitiveTypeTriangle && indexCount==6 && instanceCount==1 ? 4u:0u));
    if (!ok) fprintf(stderr, "XCM drawIndexedPrimitives FAILED:''')
    change('        bool ok = xm2v_render_encoder_draw_primitives(',
           '        ++surface20::statistics[7];\n        bool ok = xm2v_render_encoder_draw_primitives(')
    change('    bool ok = xm2v_render_encoder_draw_indexed_primitives(',
           '    ++surface20::statistics[8];\n    bool ok = xm2v_render_encoder_draw_indexed_primitives(')
    change('            [tex syncToIOSurface];',
           '''            [tex syncToIOSurface];
            if (self.status==MTLCommandBufferStatusCompleted)
                surface20::stored(tex,_s20Multiple ? 0:_s20Surface,_s20Kinds);''')
    change('    Xm2vRenderEncoder *eh = xm2v_render_encoder_new(_handle, &rd);',
           """    if (surface20::attachment(self,desc)) {
        ++_s20Loads;
        rd.color_attachments[0].at.load_action=MTLLoadActionLoad;
    }
    Xm2vRenderEncoder *eh = xm2v_render_encoder_new(_handle, &rd);""")
    change('    BOOL _committed;', """    BOOL _committed;
    BOOL _s20Mixed;
    BOOL _s20Multiple;
    unsigned _s20Surface,_s20Kinds;
    unsigned _s20Loads;
    id _s20Render;
    BOOL _s20First;
    NSMutableArray *_s20Ops;
    Xm2vBlitEncoder *_s20Held;""")
    change('    NSData *_metallibData;', '    NSData *_metallibData;\n    BOOL _s20Source;')
    change('    Xm2vRenderPipeline *_handle;', '    Xm2vRenderPipeline *_handle;\n    BOOL _s20Triangle,_s20Eligible;\n    surface20::air::Plan _s20Program;\n    MTLVertexDescriptor *_s20Layout;\n    MTLPixelFormat _s20Format;')
    change('    return xcmDev_newLibraryFromNSData(self, metallib, "source", error);',
           """    id lib=xcmDev_newLibraryFromNSData(self, metallib, "source", error);
    if (!options && [lib isKindOfClass:XcmLibrary.class] && [source isEqual:surface20::source()])
        ((XcmLibrary *)lib)->_s20Source=YES;
    return lib;""")
    change('    if (rp) {\n        rp->_vName', """    if (rp) {
        rp->_s20Triangle=surface20::pipeline(desc);
        if (!rp->_s20Triangle) rp->_s20Eligible=surface20::lower(desc,rp);
        rp->_vName""")
    change('- (id<MTLRenderCommandEncoder>)renderCommandEncoderWithDescriptor:(MTLRenderPassDescriptor *)desc {',
           """- (id<MTLRenderCommandEncoder>)renderCommandEncoderWithDescriptor:(MTLRenderPassDescriptor *)desc {
    if (_handle && !_s20Mixed && !_s20Held && !_s20Render && (surface20::simple(desc) || surface20::candidate(desc))) {
        S20Layer *encoder=[S20Layer new];
        encoder->ops=[NSMutableArray array];\n        encoder->cb=self;
        encoder->pass=[desc copy];
        _s20Render=encoder;
        [self retainResource:desc.colorAttachments[0].texture];
        return (id<MTLRenderCommandEncoder>)encoder;
    }
    return [self s20Legacy:desc];
}
- (id<MTLRenderCommandEncoder>)s20Legacy:(MTLRenderPassDescriptor *)desc {""")
    change('        _committed = YES;', """        _committed = YES;
        if (_handle) {
            _s20First=surface20::pending.fetch_add(1)==0;
            surface20::drain(self,_s20First || surface20::drawProbe);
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
                edited.append("    if (surface20::append(_cmdBuf,(XcmBuffer *)src,srcOff,(XcmBuffer *)dst,dstOff,size,0)) return;\n")
            elif "fill_buffer(" in line:
                edited.append("    if (surface20::append(_cmdBuf,nil,0,(XcmBuffer *)buffer,range.location,range.length,value)) return;\n")
            elif "synchronize_buffer(" in line or "synchronize_texture(" in line:
                # Preserve the unbraced if/else chain.
                if "synchronize_buffer(" in line:
                    edited.insert(-1, "    surface20::other(_cmdBuf,_handle);\n")
                edited.append(line)
                continue
            edited.append("    surface20::other(_cmdBuf,_handle);\n")
        edited.append(line)
    if seen != 17:
        raise ValueError("unexpected blit command count")
    change(blit, ''.join(edited))
    change('    if (_handle) { xm2v_blit_encoder_end(_handle); _handle = nullptr; }\n    [_retained',
           '''    if (_handle && _cmdBuf->_s20Ops.count) {
        _cmdBuf->_s20Held=_handle;
        _handle=nullptr;
    }
    if (_handle) { xm2v_blit_encoder_end(_handle); _handle = nullptr; }
    [_retained''')
    change('if (_handle) { xm2v_command_buffer_release(_handle);',
           'if (_s20Held) xm2v_blit_encoder_end(_s20Held); if (_handle) { xm2v_command_buffer_release(_handle);')
    change('    Xm2vBlitEncoder *eh = xm2v_blit_encoder_new(_handle);',
           '''    if (_s20Held || _s20Render) surface20::finish(self,nullptr,false);
    Xm2vBlitEncoder *eh = xm2v_blit_encoder_new(_handle);''')
    change('    Xm2vComputeEncoder *eh = xm2v_compute_encoder_new(_handle);',
           '''    surface20::finish(self,nullptr,false);
    ++surface20::computing;
    Xm2vComputeEncoder *eh = xm2v_compute_encoder_new(_handle);''')
    change('    Xm2vRenderPassDesc rd = {};', '''    surface20::finish(self,nullptr,false);
    ++surface20::rendering;
    Xm2vRenderPassDesc rd = {};''')
    change('    [self retainResource:event];',
           '    surface20::finish(self,nullptr,false);\n    [self retainResource:event];', 3)
    change('        bool ok = xm2v_command_buffer_commit(_handle);',
           '''        bool ok;
        @synchronized(_queue) {
            // Do not pass an outstanding command, event or texture writer.
            // Never wait on another queue from commit().
            surface20::finish(self,nullptr,_s20First || surface20::blitProbe);
            ok = xm2v_command_buffer_commit(_handle);
            if (!needsWait) --surface20::pending;
        }''')
    change('                uint32_t st = xm2v_command_buffer_status(_handle);',
           '''                uint32_t st = xm2v_command_buffer_status(_handle);
                if (wok && st==MTLCommandBufferStatusCompleted && _s20Loads)
                    surface20::detail[9].fetch_add(_s20Loads);
                --surface20::pending;''')
    return src


def overlay(src):
    changes = [
        ('static id xcmDev_newBufferBytes(id self, SEL, const void *pointer, NSUInteger length, MTLResourceOptions opts) {',
         '#include "SurfaceTransfer.h"\n'
         'static id xcmDev_newBufferBytes(id self, SEL, const void *pointer, NSUInteger length, MTLResourceOptions opts) {'),
        ('    Xm2vBuffer *b = xm2v_buffer_new(gXm2vDevice, length, opts, pointer);',
         '    if (id result = surface20::gpuBuffer(self,pointer,length,opts)) return result;\n'
         '    Xm2vBuffer *b = xm2v_buffer_new(gXm2vDevice, length, opts, pointer);'),
        ('    gSingletonDevice = dev;', '    gSingletonDevice = dev;\n    surface20::start(dev,port);'),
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
