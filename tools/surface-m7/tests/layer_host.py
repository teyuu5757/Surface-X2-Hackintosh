#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Mac only. Build an isolated XCM overlay routing selector 21 to the Mac's
own Metal instead of IOKit. No driver installation, Surface or system changes."""
from pathlib import Path
import argparse,subprocess as sp, tempfile,os,shutil
here=Path(__file__).resolve().parent
base=here.parent/'metal-plugin'
args=argparse.ArgumentParser(description=__doc__)
for name in ('xnulinux','cpu'): args.add_argument(name,type=Path)
args.add_argument("--skylight",type=Path,help="test the target system SkyLight AIR library")
args.add_argument("--quartzcore",type=Path,help="also link a multi-output vertex function from the fat QuartzCore library")
opts=args.parse_args()
if opts.quartzcore and not opts.skylight: args.error("--quartzcore requires --skylight")
with tempfile.TemporaryDirectory() as td:
    d=Path(td)
    for f in base.glob('*.*'):shutil.copy(f,d/f.name)
    (d/opts.cpu.name).symlink_to(opts.cpu.resolve(),target_is_directory=True)
    def edit(f,a,b):
        file=d/f
        s=file.read_text()
        assert s.count(a)==1
        file.write_text(s.replace(a,b))
    edit("SurfaceTransfer.h","    if (!dev || !service","    if (!service) {active.store(true);return;}\n    if (!dev || !service")
    edit("SurfaceLayer.h","""            auto rc=IOConnectCallMethod(channel.load(),21,input,4,packet.data(),packet.size()*4,
                                        nullptr,nullptr,result,&received);""",
         """            auto rc=((int(*)(uint64_t*,void*,size_t,void*,size_t))dlsym(RTLD_DEFAULT,"hostRender"))(
                    input,packet.data(),packet.size()*4,result,bytes);""")
    edit('SurfaceLayer.h','    auto fail=[](unsigned i) {++airCounts[i];return false;};',
         '''    auto fail=[](unsigned i) {fprintf(stderr,"lower refused %u, reader=%d\\n",i,llvmReader!=nullptr);++airCounts[i];return false;};''')
    edit('SurfaceLayer.h','    state->_s23Layout=','    fprintf(stderr,"lowered %s %s\\n",v->_name.UTF8String,f->_name.UTF8String);\n    state->_s23Layout=')
    edit('SurfaceLayer.h','        ++surface23::airCounts[7];','        fprintf(stderr,"replay %lu\\n",(unsigned long)ops.count); ++surface23::airCounts[7];')
    plug=d/'SurfaceMetalR23.bundle'
    sp.run(['python3','-B',d/'build.py',opts.xnulinux,opts.cpu,plug],check=True)
    for arch in ('arm64','arm64e'):
        sp.run(['xcrun','clang++','-O1','-std=c++20','-fobjc-arc','-arch',arch,'-mmacosx-version-min=27.0',
                '-Wl,-export_dynamic',here/'layer_host.mm','-framework','Foundation','-framework','Metal',
                '-framework','IOSurface','-o',d/arch],check=True)
        sp.run([d/arch,plug,here.parent/'Layer.metal',*([opts.skylight] if opts.skylight else []),*([opts.quartzcore] if opts.quartzcore else [])],check=True,timeout=120)
