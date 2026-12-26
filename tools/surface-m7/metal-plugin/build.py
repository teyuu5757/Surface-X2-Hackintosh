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
NAME = "SurfaceMetalR30"
HERE = Path(__file__).resolve().parent


def encoders(src):
    """Pin the intercepted Objective-C entry points to the reviewed upstream revision."""
    def change(a, b, count=1):
        nonlocal src
        if src.count(a) != count:
            raise ValueError("unexpected encoder entry " + a[:50])
        src = src.replace(a, b)

    change('@interface XcmRenderPipeline :', '#include "SurfaceAIR.h"\n@interface XcmRenderPipeline :')
    change('    Xm2vDepthStencil *_handle;', '    Xm2vDepthStencil *_handle;\n    BOOL _s29Neutral; MTLDepthStencilDescriptor *_s29Depth;')
    change('    return ds ? [[XcmDepthStencil alloc] initWithHandle:ds device:self] : nil;',
           """    if (!ds) return nil;
    XcmDepthStencil *state=[[XcmDepthStencil alloc] initWithHandle:ds device:self];
    auto inert=[](MTLStencilDescriptor *s) {
        return !s || (s.stencilCompareFunction==MTLCompareFunctionAlways &&
            (!s.writeMask || (s.stencilFailureOperation==MTLStencilOperationKeep &&
                s.depthFailureOperation==MTLStencilOperationKeep &&
                s.depthStencilPassOperation==MTLStencilOperationKeep)));
    };
    if (state) state->_s29Depth=[desc copy];
    if (state) state->_s29Neutral=desc && !desc.depthWriteEnabled &&
        desc.depthCompareFunction==MTLCompareFunctionAlways &&
        inert(desc.frontFaceStencil) && inert(desc.backFaceStencil);
    return state;""")
    change('    Xm2vSampler *_handle;' , '    Xm2vSampler *_handle;\n    unsigned _s29Filter;')
    change('    return s ? [[XcmSampler alloc] initWithHandle:s device:self] : nil;',
           """    XcmSampler *sam=s ? [[XcmSampler alloc] initWithHandle:s device:self] : nil;
    if (sam && desc.sAddressMode==MTLSamplerAddressModeClampToEdge &&
        desc.tAddressMode==MTLSamplerAddressModeClampToEdge && desc.minFilter==desc.magFilter &&
        desc.mipFilter==MTLSamplerMipFilterNotMipmapped && desc.maxAnisotropy==1 &&
        desc.compareFunction==MTLCompareFunctionNever)
        sam->_s29Filter=(desc.magFilter==MTLSamplerMinMagFilterLinear ? 2:1) |
            (desc.normalizedCoordinates ? 0:4);
    return sam;""")
    change('    void *directPfn = directDylib.empty() ? nullptr : xcmLoadDirectDriver(directDylib);',
           """    void *directPfn = directDylib.empty() ? nullptr : xcmLoadDirectDriver(directDylib);
    surface29::loadReader(lvpDylib.c_str());""")
    change('@interface XcmComputeEncoder :', """namespace surface29 {
    static std::atomic<unsigned> statistics[10]{},detail[10]{},airCounts[32]{},pipeCounts[16]{},routeCounts[32]{},diagCounts[32]{},masks[16]{};
    // One observation per original Metal draw. Keep CPU texture traffic
    // and compatibility encoders separate from shader job receipts.
    enum class Audit : unsigned {
        Offered,Completed,Failed,NoPixels,CompatDraw,DrawError,
        CpuRead,CpuWrite,Convert,Bridge,UnprovedLoad,UnprovedSample,
        Private,External,View,UnknownPrefix,SameWriter,Busy,Other,
        Alpha,FloatSDR,Shadow,Blur,Dispatch,DispatchError,Copy,CopyError,
        Mipmap,MipmapError,GpuBlit,Forwarded,Skipped
    };
    static std::atomic<unsigned> auditCounts[32]{};
    static void audit(Audit key,unsigned n=1) {
        auditCounts[unsigned(key)].fetch_add(n,std::memory_order_relaxed);
    }
    // Count the terminal method, not each forwarding overload. Count a
    // rejected operation even if XCM returns before reaching the backend.
    struct OperationAudit {
        Audit accepted,failed;
        bool reached=false;
        template<class F,class... A> bool encode(F fn,A... args) {
            bool ok=fn(args...);
            reached=true;
            audit(ok ? accepted:failed);
            return ok;
        }
        ~OperationAudit() {if (!reached) audit(Audit::Skipped);}
    };
    // Bounded counters and masks. No resource addresses or names.
    static void mark(unsigned word,unsigned bit) {
        if (word<16 && bit<32) masks[word].fetch_or(1u<<bit,std::memory_order_relaxed);
    }
    enum class PathStat : unsigned {
        Src,Priv,IOS,DirectOK,DirectFail,Rows,Stage,StageOK,
        TimeOut,Layout,Lock,UnsupportedRead,Pitch,OtherRead,Simplified,Phi,
        Uniform,Branch,Select,Half,VFlow,FFlow,VOp,FOp,
        Ready,MixedOK,Hazard,Pending,Split,Replay,Blits,AppBlits
    };
    static std::atomic<unsigned> pathCounts[32]{};
    static void note(PathStat field) {++pathCounts[unsigned(field)];}
    enum class OutStat : unsigned {
        Dest,Private,Shared,Surface,Direct,DirectFail,Denied,Queued,
        Retired,CmdErr,Alloc,Encode,End,Cap,Forward,Load,
        Chain,Block,Late,Fence,Alias,Discard,Switch,Multi,
        Fold,Flag,Cmp,Varying,Opaque,Limit,Intrinsic,Arith
    };
    static std::atomic<unsigned> outCounts[32]{};
    static void track(OutStat field,unsigned n=1) {
        outCounts[unsigned(field)].fetch_add(n,std::memory_order_relaxed);
    }
    enum class ExecStat : unsigned {
        Stack,Promote,Inline,Prune,Table,Vid,Arm,Missing,
        Mip,Array,Multi,Volume,Depth,Level,Slice,Stored,
        Split,Order,Wait,Ready,Frozen,Hazard,Load,Sample,
        Local,Call,Math,Mem,Cast,Phi,Complex,Other
    };
    static std::atomic<unsigned> execCounts[32]{};
    static void observe(ExecStat field,unsigned n=1) {
        execCounts[unsigned(field)].fetch_add(n,std::memory_order_relaxed);
    }
    enum class Why : unsigned {
        FCInit,FCMeta,FCType,FCStore,FCGuard,FCLimit,FCOK,FCBad,
        Read,Gather,Sample,Math,Cast,Clamp,Half,Other,
        Extra,Ignored,Mip,Plane,Size,Store,Alias,Load,
        Snapshot,Untracked,Buffer,Ordered,Deferred,Busy,StoreOK,Replay
    };
    static std::atomic<unsigned> whyCounts[32]{};
    static void why(Why field,unsigned n=1) {
        whyCounts[unsigned(field)].fetch_add(n,std::memory_order_relaxed);
    }
    enum class PassStat : unsigned {
        Probe,Wait,Slow,Timeout,CmdError,Mismatch,OK,NoDraw,
        MRT,Slot1,Slot2,SplitDraw,SplitOK,Mask,Zero,Declared,
        Larger,Smaller,Passive,DepthTest,DepthPass,DepthFail,Stencil,DSStore,
        Fetched,History,Fresh,Unknown,Clear,AuxOutput,Translate,Replay
    };
    static std::atomic<unsigned> passCounts[32]{};
    static void countPass(PassStat field,unsigned n=1) {
        passCounts[unsigned(field)].fetch_add(n,std::memory_order_relaxed);
    }
    enum DiagStat {Typed,Vector,Unset,BadType,Ctor,Flow,Op,Args,
                   Inline,Shared,Mirror,Direct,Private,Unbound,Bounds,NoMap,
                   Stride,Fetch,Blit,Run,Replay,Barrier,Limit,HalfRG,
                   Gamma,RGB10,ZeroMask,OtherRT,Unsupported,Inactive,Indexed,VertexID};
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
        if (cb->_s29Surface && cb->_s29Surface!=sid) cb->_s29Multiple=YES;
        cb->_s29Surface=sid;
        cb->_s29Kinds|=kind;
    }
    // Legacy render buffers may be writable, even if the deferred draw
    // only needs an index buffer. Remember bindings, not just attachments.
    static void exposed(XcmCommandBuffer *cb,id resource) {
        if (!cb || !resource || cb->_s30OpaqueBuffers) return;
        auto *b=(XcmBuffer *)resource;
        if (![b isKindOfClass:XcmBuffer.class] || !b->_handle || b->_fallbackPtr) {
            cb->_s30OpaqueBuffers=YES;return;
        }
        for (unsigned i=0;i<cb->_s30Bound;i++) if (cb->_s30Buffers[i]==b) return;
        if (cb->_s30Bound==16) {cb->_s30OpaqueBuffers=YES;return;}
        cb->_s30Buffers[cb->_s30Bound++]=b;
    }
}
@interface XcmComputeEncoder :""")
    # Only the regular allocate/copy constructors create standalone storage.
    # The NoCopy, imported and IOSurface-backed constructors stay untrusted.
    change('    Xm2vBuffer *_handle;', '    Xm2vBuffer *_handle;\n    BOOL _s30Owned;')
    change('    return b ? [[XcmBuffer alloc] initWithHandle:b device:self options:opts] : nil;',
           """    XcmBuffer *owned=b ? [[XcmBuffer alloc] initWithHandle:b device:self options:opts] : nil;
    if (owned) owned->_s30Owned=YES;
    return owned;""",2)
    change('    Xm2vRenderEncoder *_handle;', '    Xm2vRenderEncoder *_handle;\n    unsigned _s29Target;')
    change('    return eh ? (id<MTLRenderCommandEncoder>)[[XcmRenderEncoder alloc] initWithHandle:eh device:_device commandBuffer:self] : nil;',
           '''    if (!eh) return nil;
    XcmRenderEncoder *enc=[[XcmRenderEncoder alloc] initWithHandle:eh device:_device commandBuffer:self];
    auto *att=desc.colorAttachments[0];
    XcmTexture *target=(XcmTexture *)att.texture;
    if (enc && [target isKindOfClass:XcmTexture.class] && target->_iosurface &&
        !target->_iosurfacePlane && !att.level && !att.slice && !att.depthPlane &&
        att.storeAction==MTLStoreActionStore && target->_width==2880 && target->_height==1920)
        enc->_s29Target=IOSurfaceGetID(target->_iosurface);
    return (id<MTLRenderCommandEncoder>)enc;''')
    # A descriptor can refuse a pass before its pipeline is even bound.
    # Preserve that first reason and record the first rejected binding too.
    change('    _curPso = (XcmRenderPipeline *)pipelineState;',
           """    _curPso = (XcmRenderPipeline *)pipelineState;
    if (_cmdBuf && !_curPso->_s29Eligible && !_curPso->_s29Triangle &&
        !_cmdBuf->_s30Cost.fields[surface29::Cost::Pipeline])
        _cmdBuf->_s30Cost.fields[surface29::Cost::Pipeline]=_curPso->_s30Reject;""")
    change('        if (!ok) fprintf(stderr, "XCM drawPrimitives FAILED:',
           '''        if (ok && vertexCount && instanceCount) surface29::encoded(_cmdBuf,_s29Target,1);
        if (!ok) fprintf(stderr, "XCM drawPrimitives FAILED:''')
    change('    if (!ok) fprintf(stderr, "XCM drawIndexedPrimitives FAILED:',
           '''    if (ok && indexCount && instanceCount)
        surface29::encoded(_cmdBuf,_s29Target,2u |
            (primitiveType==MTLPrimitiveTypeTriangle && indexCount==6 && instanceCount==1 ? 4u:0u));
    if (!ok) fprintf(stderr, "XCM drawIndexedPrimitives FAILED:''')
    change('        bool ok = xm2v_render_encoder_draw_primitives(',
           '        ++surface29::statistics[7];\n        bool ok = xm2v_render_encoder_draw_primitives(')
    change('    bool ok = xm2v_render_encoder_draw_indexed_primitives(',
           '    ++surface29::statistics[8];\n    bool ok = xm2v_render_encoder_draw_indexed_primitives(')
    change('        _iosurfaceFlushed = YES;', '''        _iosurfaceFlushed = YES;
        _s30Cost.finish();''')
    # The upstream "flushed" flag is set BEFORE the copies. Never wait for
    # the writer's object monitor while holding the current queue/CB.
    change('        [_dirtyIOSurfaceTextures removeAllObjects];',
           '''        [_dirtyIOSurfaceTextures removeAllObjects];
        if (self.status==MTLCommandBufferStatusCompleted)
            __atomic_store_n(&_s30Published,1u,__ATOMIC_RELEASE);''')
    change('            [tex syncToIOSurface];',
           '''            { surface29::Timed timer{_s30Cost,surface29::Cost::Flush};
              [tex syncToIOSurface]; }
            _s30Cost.fields[surface29::Cost::Originals]=std::min(65535u,_s30Originals);
            if (self.status==MTLCommandBufferStatusCompleted)
                surface29::stored(tex,_s29Multiple ? 0:_s29Surface,_s29Kinds,_s30Routes,_s30Cost);''')
    change('    Xm2vRenderEncoder *eh = xm2v_render_encoder_new(_handle, &rd);',
           """    if (surface29::attachment(self,desc)) {
        ++_s29Loads;
        rd.color_attachments[0].at.load_action=MTLLoadActionLoad;
    }
    Xm2vRenderEncoder *eh = xm2v_render_encoder_new(_handle, &rd);""")
    # Distinct XCM texture objects can be views of the same storage.
    # Keep the original allocation alive when recording ordered accesses.
    change('    Xm2vTexture *_handle;', '    Xm2vTexture *_handle;\n    XcmTexture *_s29Root;\n    NSUInteger _s30Mip,_s30Slice;\n    BOOL _s30Opaque;')
    change('    if (view && _iosurface && levelRange.location == 0 && sliceRange.location == 0) {',
           """    if (view) {
        view->_s29Root=_s29Root ?: self;
        // SnapMetal tracks the parent. XCM views can also be nested. Only
        // plain 2D ranges can be expressed in the root's coordinate space.
        view->_s30Opaque=_s30Opaque || pixelFormat!=_pixelFormat || swizzle ||
            (_textureType!=MTLTextureType2D && _textureType!=MTLTextureType2DArray) ||
            (textureType!=MTLTextureType2D && textureType!=MTLTextureType2DArray) ||
            !levelRange.length || levelRange.location>=_mipLevels ||
            levelRange.length>_mipLevels-levelRange.location ||
            !sliceRange.length || sliceRange.location>=_arrayLength ||
            sliceRange.length>_arrayLength-sliceRange.location ||
            (textureType==MTLTextureType2D && sliceRange.length!=1);
        if (!view->_s30Opaque) {
            view->_s30Mip=_s30Mip+levelRange.location;
            view->_s30Slice=_s30Slice+sliceRange.location;
        }
    }
    if (view && _iosurface && levelRange.location == 0 && sliceRange.location == 0) {""")
    change('@interface XcmCommandBuffer : XcmObject {', '#include "SurfaceCost.h"\n@interface XcmCommandBuffer : XcmObject {')
    change('    BOOL _committed;', """    BOOL _committed;
    surface29::Cost _s30Cost;
    unsigned _s30Published;
    BOOL _s30OpaqueBuffers;
    unsigned _s30Bound;
    XcmBuffer *_s30Buffers[16];
    unsigned _s30Originals,_s30Routes;
    BOOL _s29Mixed,_s29Draining,_s29Blocked;
    unsigned _s29OrderedJobs,_s29MixedJobs,_s29OrderedBytes;
    BOOL _s29Multiple;
    unsigned _s29Surface,_s29Kinds;
    unsigned _s29Loads;
    id _s29Render;
    NSMutableArray *_s29Prior;
    BOOL _s29First,_s29UnknownWrites;
    unsigned _s29Count;
    XcmTexture *_s29Writes[16];
    NSUInteger _s30WrittenMip[16],_s30WrittenSlice[16];""")
    change('    NSData *_metallibData;', '    NSData *_metallibData;\n    BOOL _s29Source;')
    change('    Xm2vRenderPipeline *_handle;', '    Xm2vRenderPipeline *_handle;\n    BOOL _s29Triangle,_s29Eligible;\n    unsigned _s30Reject;\n    std::vector<surface29::air::Plan> _s29Programs[3]; uint32_t _s29Colors; MTLPixelFormat _s29Formats[3];\n    surface29::air::Condition _s29Test[2];\n    MTLVertexDescriptor *_s29Layout;\n    MTLPixelFormat _s29Format;\n    unsigned _s29Write;')
    change('    return xcmDev_newLibraryFromNSData(self, metallib, "source", error);',
           """    id lib=xcmDev_newLibraryFromNSData(self, metallib, "source", error);
    if (!options && [lib isKindOfClass:XcmLibrary.class] && [source isEqual:surface29::source()])
        ((XcmLibrary *)lib)->_s29Source=YES;
    return lib;""")
    change('    if (rp) {\n        rp->_vName', """    if (rp) {
        rp->_s29Triangle=surface29::pipeline(desc);
        if (!rp->_s29Triangle) rp->_s29Eligible=surface29::lower(desc,rp);
        rp->_vName""")
    change('- (id<MTLRenderCommandEncoder>)renderCommandEncoderWithDescriptor:(MTLRenderPassDescriptor *)desc {',
           """- (id<MTLRenderCommandEncoder>)renderCommandEncoderWithDescriptor:(MTLRenderPassDescriptor *)desc {
    if (!_s30Cost.opened) _s30Cost.opened=surface29::Cost::now();
    S29Layer *prior=_s29Render;
    bool room=_s29Prior.count+unsigned(prior!=nil)<8;
    if (!room) ++surface29::diagCounts[surface29::Limit];
    bool split=_s29Mixed && !_s29Blocked && desc &&
        (desc.colorAttachments[0].loadAction!=MTLLoadActionLoad || prior ||
         (_s29Count && !_s29UnknownWrites));
    bool available=_handle && (!_s29Mixed || split) && room && (!prior || (prior->ended && !prior->original));
    unsigned attachmentCheck=0;
    if (available && (surface29::simple(desc) || surface29::candidate(desc,&attachmentCheck,true))) {
        S29Layer *encoder=[S29Layer new];
        encoder->ops=[NSMutableArray array];\n        encoder->cb=self;
        encoder->pass=[desc copy];
        if (prior) {
            if (!_s29Prior) _s29Prior=[NSMutableArray array];
            [_s29Prior addObject:prior];
            ++surface29::pipeCounts[surface29::Queued];
        }
        _s29Render=encoder;
        [self retainResource:desc.colorAttachments[0].texture];
        return (id<MTLRenderCommandEncoder>)encoder;
    }
    if (surface29::active.load()) {
        _s30Cost.first(available ? surface29::Cost::Attachment:surface29::Cost::Early,0,attachmentCheck);
        ++surface29::airCounts[available ? 27:28];
        if (available) ++surface29::pipeCounts[surface29::BadAttachment];
        else if (_s29Mixed) ++surface29::routeCounts[surface29::Mixed];
    }
    return [self s29Legacy:desc];
}
- (id<MTLRenderCommandEncoder>)s29Legacy:(MTLRenderPassDescriptor *)desc {""")
    change('        _committed = YES;', """        _committed = YES;
        _s30Cost.begin();
        surface29::Timed s30Drain{_s30Cost,surface29::Cost::Drain};
        if (_handle) {
            _s29First=surface29::pending.fetch_add(1)==0;
            _s29Draining=YES;
            @try {surface29::drain(self,_s29First || surface29::drawProbe || surface29::blitProbe);}
            @finally {_s29Draining=NO;}
        }""")
    change('@interface XcmBlitEncoder :', '#include "SurfaceBlit.h"\n#include "SurfaceRender.h"\n@interface XcmBlitEncoder :')
    start, end = src.index('@implementation XcmBlitEncoder'), src.index('/* ======================== CommandBuffer & Queue')
    blit = src[start:end]
    # Leave XCM's actual blit commands intact. Count its fallback calls
    # only when they execute, including the suffix of a partial transfer.
    lines=blit.splitlines(keepends=True)
    calls=[line for line in lines if line.lstrip().startswith("xm2v_blit_encoder_")]
    if len(calls)!=17:
        raise ValueError("unexpected blit command count")
    for line in set(calls):
        # A comma expression also preserves the single-statement if/else.
        blit=blit.replace(line,line.replace("xm2v_blit_encoder_", "++surface29::compatBlits, xm2v_blit_encoder_"))
    change(src[start:end],blit)
    change('- (id<MTLBlitCommandEncoder>)blitCommandEncoder {', """- (id<MTLBlitCommandEncoder>)blitCommandEncoder {
    S29Layer *prior=_s29Render;
    if (_handle && surface29::active.load() && !_s29Mixed &&
        _s29Prior.count+unsigned(prior!=nil)<8 && (!prior || (prior->ended && !prior->original))) {
        if (prior) {
            if (!_s29Prior) _s29Prior=[NSMutableArray array];
            [_s29Prior addObject:prior];
            ++surface29::pipeCounts[surface29::Queued];
            _s29Render=nil;
        }
        S29Blits *enc=[S29Blits new];
        enc->cb=self;enc->ops=[NSMutableArray array];
        return (id<MTLBlitCommandEncoder>)enc;
    }
    return [self s29LegacyBlit];
}
- (id<MTLBlitCommandEncoder>)s29LegacyBlit {
    _s30Routes|=8;
    surface29::barrier(self,0);""")
    change('    Xm2vComputeEncoder *eh = xm2v_compute_encoder_new(_handle);',
           '''    surface29::barrier(self,1);
    _s30Routes|=4;
    ++surface29::computing;
    Xm2vComputeEncoder *eh = xm2v_compute_encoder_new(_handle);''')
    change('    Xm2vRenderPassDesc rd = {};', '''    surface29::barrier(self,2);
    surface29::rememberPass(self,desc);
    _s30Routes|=2;
    ++surface29::rendering;
    Xm2vRenderPassDesc rd = {};''')
    change('    xm2v_render_encoder_set_vertex_texture(_handle, th, (uint32_t)index);',
           '''    if (th && ([texture usage]&MTLTextureUsageShaderWrite)) _cmdBuf->_s29UnknownWrites=YES;
    xm2v_render_encoder_set_vertex_texture(_handle, th, (uint32_t)index);''')
    change('    if (!xm2v_render_encoder_set_fragment_texture(_handle, th, (uint32_t)index))',
           '''    if (th && ([texture usage]&MTLTextureUsageShaderWrite)) _cmdBuf->_s29UnknownWrites=YES;
    if (!xm2v_render_encoder_set_fragment_texture(_handle, th, (uint32_t)index))''')
    change('        xm2v_render_encoder_use_texture(_handle, xt->_handle,',
           '''        if (u & MTLResourceUsageWrite) _cmdBuf->_s29UnknownWrites=YES;
        xm2v_render_encoder_use_texture(_handle, xt->_handle,''')
    for call, resource in (('    xm2v_render_encoder_set_vertex_buffer(', 'buffer'),
                           ('    if (!xm2v_render_encoder_set_fragment_buffer(', 'buffer'),
                           ('        xm2v_render_encoder_use_buffer(', 'r')):
        change(call, f'    surface29::exposed(_cmdBuf,{resource});\n'+call)
    change('    [self retainResource:event];',
           '    surface29::barrier(self,3);\n    [self retainResource:event];', 3)
    change('        needsWait = (nSched || nComp || nDirty || nRet);',
           '        needsWait = (nSched || nComp || nDirty || nRet || _s30Originals);')
    change('        bool ok = xm2v_command_buffer_commit(_handle);',
           '''        bool ok;
        @synchronized(_queue) {
            // Do not pass an outstanding command, event or texture writer.
            // Never wait on another queue from commit().
            auto before=surface29::Cost::now();
            ok = xm2v_command_buffer_commit(_handle);
            auto after=surface29::Cost::now();
            _s30Cost.add(surface29::Cost::Commit,after-before);
            __atomic_store_n(&_s30Cost.sent,after,__ATOMIC_RELEASE);
            if (!needsWait) --surface29::pending;
        }''')
    change('                uint32_t st = xm2v_command_buffer_status(_handle);',
           '''                uint32_t st = xm2v_command_buffer_status(_handle);
                if (_s30Originals) {
                    bool done=wok && st==MTLCommandBufferStatusCompleted;
                    surface29::audit(done ? surface29::Audit::Completed:surface29::Audit::Failed,_s30Originals);
                }
                if (_s29OrderedJobs) {
                    if (wok && st==MTLCommandBufferStatusCompleted) {
                        surface29::airCounts[6].fetch_add(_s29OrderedJobs);
                        surface29::track(surface29::OutStat::Retired,_s29OrderedJobs);
                        surface29::pathCounts[unsigned(surface29::PathStat::MixedOK)].fetch_add(_s29MixedJobs);
                    } else surface29::track(surface29::OutStat::CmdErr,_s29OrderedJobs);
                }
                if (wok && st==MTLCommandBufferStatusCompleted && _s29Loads)
                    surface29::detail[9].fetch_add(_s29Loads);
                // Keep the lease until deferred IOSurface stores drain.''')
    change('            [self _flushIOSurfacesOnce];',
           '            [self _flushIOSurfacesOnce];\n            if (_handle) --surface29::pending;')
    # Hook only the pinned CPU encoder's final calls, never the internal
    # staging blits we add via headers. Reject a changed upstream ABI.
    for kind, success, failure, names in (
            ("render", "CompatDraw", "DrawError", ("draw_primitives", "draw_indexed_primitives",
                                                  "draw_primitives_indirect", "draw_indexed_primitives_indirect")),
            ("compute", "Dispatch", "DispatchError", ("dispatch_threads", "dispatch_threadgroups",
                                                     "dispatch_threadgroups_indirect")),
            ("blit", "Copy", "CopyError", ("copy_buffer_to_buffer", "copy_buffer_to_texture",
                                           "copy_texture_to_buffer", "copy_texture_to_texture",
                                           "copy_texture", "copy_texture_slices", "fill_buffer")),
            ("blit", "Mipmap", "MipmapError", ("generate_mipmaps",))):
        for method in names:
            name = f"xm2v_{kind}_encoder_{method}"
            key = name + "(_handle,"
            call = src.index(key)
            start = src.rindex("\n- (void)", 0, call)
            body = src.index(" {\n", start) + 3
            if body >= call or "\n}" in src[body:call] or "s30Op" in src[body:call]:
                raise ValueError("unexpected XCM method " + name)
            entry = ("    surface29::OperationAudit s30Op{surface29::Audit::" + success +
                     ",surface29::Audit::" + failure + "};\n")
            if kind == "render":
                entry += "    if (_cmdBuf) _cmdBuf->_s30Cost.add(surface29::Cost::Compat,1);\n"
            src = src[:body]+entry+src[body:]
            change(key, "s30Op.encode(" + name + ",_handle,")
    return src


def overlay(src):
    changes = [
        ('static id xcmDev_newBufferBytes(id self, SEL, const void *pointer, NSUInteger length, MTLResourceOptions opts) {',
         '#include "SurfaceTransfer.h"\n'
         'static id xcmDev_newBufferBytes(id self, SEL, const void *pointer, NSUInteger length, MTLResourceOptions opts) {'),
        ('    Xm2vBuffer *b = xm2v_buffer_new(gXm2vDevice, length, opts, pointer);',
         '    if (id result = surface29::gpuBuffer(self,pointer,length,opts)) return result;\n'
         '    Xm2vBuffer *b = xm2v_buffer_new(gXm2vDevice, length, opts, pointer);'),
        ('    gSingletonDevice = dev;', '    gSingletonDevice = dev;\n    surface29::start(dev,port);'),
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
