#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Mac only. Build an isolated XCM overlay routing selector 36 to the Mac's
own Metal instead of IOKit. No driver installation, Surface or system changes."""
from pathlib import Path
from concurrent.futures import ThreadPoolExecutor
import argparse,subprocess as sp, tempfile,os,re,shutil,sys
here=Path(__file__).resolve().parent
gpu=here.parents[1]/'drivers/gpu'
base=gpu/'metal-plugin'
args=argparse.ArgumentParser(description=__doc__)
for name in ('xnulinux','cpu'): args.add_argument(name,type=Path)
args.add_argument("--skylight",type=Path,help="test the target system SkyLight AIR library")
args.add_argument("--quartzcore",type=Path,help="also link a multi-output vertex function from the fat QuartzCore library")
args.add_argument("--renderbox",type=Path,help="exercise a vertex-id quad from the target RenderBox library")
args.add_argument("--source",type=Path,default=base,help="plug-in sources of another revision, for a before/after comparison")
args.add_argument("--queue",choices=("check","report","trace","input","queue","batch","reuse","reuse-report","kept","kept-report","stores","stores-report"),help="only run one independent part, or 'check' for all but the single passes. 'report' and the parts ending in it print an older revision without judging it")
opts=args.parse_args()
if opts.renderbox and not opts.quartzcore: args.error("--renderbox requires --quartzcore")
if opts.quartzcore and not opts.skylight: args.error("--quartzcore requires --skylight")
with tempfile.TemporaryDirectory() as td:
    d=Path(td)
    for f in opts.source.glob('*.*'):shutil.copy(f,d/f.name)
    (d/opts.cpu.name).symlink_to(opts.cpu.resolve(),target_is_directory=True)
    def edit(f,a,b):
        file=d/f
        s=file.read_text()
        assert s.count(a)==1
        file.write_text(s.replace(a,b))
    edit("SurfaceTransfer.h","    if (!dev || !service","    if (!service) {active.store(true);return;}\n    if (!dev || !service")
    edit('build.py','@finally {_s29Draining=NO;}',
         '@finally {_s29Draining=NO; ((void(*)(const unsigned*))dlsym(RTLD_DEFAULT,"hostCost"))(_s30Cost.fields);}')
    # Keep injected read errors and route tracing out of the shipped bundle.
    fault='((int(*)())dlsym(RTLD_DEFAULT,"hostFault"))()'
    edit('SurfaceBlit.h','if (!writersDone(sid))','if ('+fault+'==6 || !writersDone(sid))')
    edit('SurfaceBlit.h','if (IOSurfaceGetSeed(s)!=ref.seed)','if ('+fault+'==7 || IOSurfaceGetSeed(s)!=ref.seed)')
    edit('SurfaceLayer.h','if (!t->_iosurfaceInPlace || !readPlane','if ('+fault+'==8 || !t->_iosurfaceInPlace || !readPlane')
    edit('SurfaceBlit.h','if (!t->_iosurface || !t->_iosurfaceInPlace) return deny',
         'if ('+fault+'==9 || !t->_iosurface || !t->_iosurfaceInPlace) return deny')
    edit('build.py','++pathCounts[unsigned(field)];',
         '++pathCounts[unsigned(field)]; ((void(*)(unsigned))dlsym(RTLD_DEFAULT,"hostPath"))(unsigned(field));')
    edit('SurfaceLayer.h','        ok=xm2v_texture_get_bytes(',
         '        ok=(!source || !((int(*)())dlsym(RTLD_DEFAULT,"hostFault"))()) && xm2v_texture_get_bytes(')
    edit('SurfaceLayer.h','    bool copy=enc && xm2v_blit_encoder_copy_texture_to_buffer(',
         '    bool copy=enc && ((int(*)())dlsym(RTLD_DEFAULT,"hostFault"))()!=2 && xm2v_blit_encoder_copy_texture_to_buffer(')
    edit('build.py','passCounts[unsigned(field)].fetch_add(n,std::memory_order_relaxed);',
         'passCounts[unsigned(field)].fetch_add(n,std::memory_order_relaxed); ((void(*)(unsigned,unsigned))dlsym(RTLD_DEFAULT,"hostPass"))(unsigned(field),n);')
    edit('build.py','execCounts[unsigned(field)].fetch_add(n,std::memory_order_relaxed);',
         'execCounts[unsigned(field)].fetch_add(n,std::memory_order_relaxed); ((void(*)(unsigned,unsigned))dlsym(RTLD_DEFAULT,"hostExec"))(unsigned(field),n);')
    edit('build.py','auditCounts[unsigned(key)].fetch_add(n,std::memory_order_relaxed);',
         'auditCounts[unsigned(key)].fetch_add(n,std::memory_order_relaxed); ((void(*)(unsigned,unsigned))dlsym(RTLD_DEFAULT,"hostAudit"))(unsigned(key),n);')
    edit('build.py','bool done=wok && st==MTLCommandBufferStatusCompleted;',
         'bool done=wok && st==MTLCommandBufferStatusCompleted && ((int(*)())dlsym(RTLD_DEFAULT,"hostFault"))()!=5;')
    edit('build.py','outCounts[unsigned(field)].fetch_add(n,std::memory_order_relaxed);',
         'outCounts[unsigned(field)].fetch_add(n,std::memory_order_relaxed); ((void(*)(unsigned,unsigned))dlsym(RTLD_DEFAULT,"hostStore"))(unsigned(field),n);')
    edit('SurfaceLayer.h','!emptyRect(region) && !xm2v_texture_replace_region(',
         '!emptyRect(region) && (((int(*)())dlsym(RTLD_DEFAULT,"hostFault"))()==3 || !xm2v_texture_replace_region(')
    edit('SurfaceLayer.h','canvas->pitch,canvas->pitch*region.height)) {','canvas->pitch,canvas->pitch*region.height))) {')
    # Count what is really encoded, in either revision.
    late=(d/'SurfaceStore.h').exists()
    file,space=('SurfaceBlit.h','    ') if late else ('SurfaceLayer.h','            ')
    edit(file,space+'bool ok=xm2v_blit_encoder_copy_buffer_to_texture(',
         space+'bool ok=((bool(*)(size_t))dlsym(RTLD_DEFAULT,"hostStored"))('+('c.pitch*r.height' if late else 'c.pitch*region.height')+') && xm2v_blit_encoder_copy_buffer_to_texture(')
    edit('build.py','if (wok && st==MTLCommandBufferStatusCompleted) {',
         'if (wok && st==MTLCommandBufferStatusCompleted && ((int(*)())dlsym(RTLD_DEFAULT,"hostFault"))()!=5) {')
    # Stub only the synchronous device transfer, leaving the real
    # command ordering, transfer ranges and XCM replay path intact.
    blit=(d/'SurfaceBlit.h').read_text()
    edit("SurfaceBlit.h",blit[blit.index("    io_connect_t port = channel.load();"):blit.index("\n}",blit.index("static bool perform("))],
         """    return ((bool(*)(const void*,void*,size_t,unsigned))dlsym(RTLD_DEFAULT,"hostBlit"))(
                src ? (const char *)xm2v_buffer_contents(src->_handle)+so:nullptr,
                (char *)xm2v_buffer_contents(dst->_handle)+off,n,value);""")
    edit("SurfaceBatch.h","""IOConnectCallMethod(channel.load(),36,input,6,packet,last-first+Wire::head,
                                    &finished,&outputs,result,&received);""",
         """((int(*)(const uint64_t*,const void*,size_t,uint64_t*,void*,size_t))dlsym(RTLD_DEFAULT,"hostRender"))(
                    input,packet,last-first+Wire::head,&finished,result,bytes);""")
    if (d/"SurfacePlace.h").exists():
        edit("SurfaceBatch.h","IOConnectCallMethod(channel.load(),37,input,6,packet,end-first+Wire::head,&done,&outputs,nullptr,nullptr)",
             """((int(*)(const uint64_t*,const void*,size_t,uint64_t*))dlsym(RTLD_DEFAULT,"hostPlace"))(input,packet,end-first+Wire::head,&done)""")
    edit('SurfaceLayer.h','    auto fail=[&](unsigned i) {state->_s30Reject|=i;++airCounts[i];return false;};',
         '''    auto fail=[&](unsigned i) {state->_s30Reject|=i;fprintf(stderr,"lower refused %u, reader=%d\\n",i,llvmReader!=nullptr);++airCounts[i];return false;};''')
    edit('SurfaceLayer.h','    state->_s29Layout=[d.vertexDescriptor copy];\n    state->_s29Format=','    fprintf(stderr,"lowered %s %s\\n",v->_name.UTF8String,f->_name.UTF8String);\n    state->_s29Layout=[d.vertexDescriptor copy];\n    state->_s29Format=')
    edit('SurfaceLayer.h','        ++surface29::airCounts[7];','        fprintf(stderr,"replay %lu\\n",(unsigned long)ops.count); ++surface29::airCounts[7];')
    plug=d/(re.search(r'^NAME = "(\w+)"',(d/'build.py').read_text(),re.M)[1]+'.bundle')
    sp.run(['python3','-B',d/'build.py',opts.xnulinux,opts.cpu,plug],check=True)
    # Independent parts of both architectures at once. Each has its own process and log.
    def compile(arch):
        sp.run(['xcrun','clang++','-O1','-std=c++20','-fobjc-arc','-arch',arch,'-mmacosx-version-min=27.0',
                '-Wl,-export_dynamic',here/'layer_host.mm','-framework','Foundation','-framework','Metal',
                '-framework','IOSurface','-o',d/arch],check=True)
    def check(job):
        arch,part=job
        with open(d/f'{arch}-{part}.log','wb') as log:
            return sp.run([d/arch,plug,gpu/'Layer.metal',*([opts.skylight] if opts.skylight else []),*([opts.quartzcore] if opts.quartzcore else []),
                *([opts.renderbox] if opts.renderbox else [])],stdout=log,stderr=sp.STDOUT,timeout=240,
               env=dict(os.environ,**({"SURFACE_QUEUE":part} if part else {}))).returncode
    archs=('arm64','arm64e')
    split=('trace','batch','input','queue','reuse','kept','stores')
    parts=split+('',) if not opts.queue else split if opts.queue=='check' else (opts.queue,)
    jobs=[(arch,part) for part in parts for arch in archs]
    with ThreadPoolExecutor(min(len(jobs),max(2,(os.cpu_count() or 2)//2))) as pool:
        list(pool.map(compile,archs))
        codes=list(pool.map(check,jobs))
    for arch,part in jobs: sys.stderr.write((d/f'{arch}-{part}.log').read_text(errors='replace'))
    bad={f'{arch} {part or "passes"}':code for (arch,part),code in zip(jobs,codes) if code}
    if bad: sys.exit(f"layer host failed: {bad}")
