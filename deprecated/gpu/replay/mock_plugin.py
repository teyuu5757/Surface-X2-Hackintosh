#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""The plug-in's sources with the kernel calls answered on the host, for plugin.sh."""
from pathlib import Path
from shutil import copyfile
import subprocess as sp
import re
import sys
here=Path(sys.argv[1])
src=Path("drivers/gpu/metal-plugin")
tmp=here/'host-stub'
tmp.mkdir(exist_ok=True)
copyfile(src/'build.py',tmp/'build.py')
for h in ('SurfaceAIR.h','SurfaceLibrary.h','SurfaceAccess.h','SurfaceLayer.h','SurfaceCost.h','SurfaceMemory.h','SurfaceTrace.h','SurfaceProgram.h','SurfaceDraw.h','SurfaceCanvas.h','SurfaceBatch.h','SurfacePlace.h','SurfaceStore.h'):copyfile(src/h,tmp/h)
s=(src/'SurfaceBlit.h').read_text()
s=s.replace('    io_connect_t port = channel.load();','    io_connect_t port=1;')
a=s.index('    size_t done=n;')
b=s.index('\n}',a)
s=s[:a]+'''    fprintf(stderr,"HOST TEST ONLY %s %zu\\n",src?"copy":"fill",n);
    if (getenv("S29_TEST_BUSY") && src) return false;
    if (src) memcpy(out+off,in+so,n);
    else memset(out+off,value,n);
    if (blitProbe) probeMask|=src ? 2:1;
    return true;'''+s[b:]
(tmp/'SurfaceBlit.h').write_text(s)
t=(src/'SurfaceTransfer.h').read_text().replace('    if (!dev || !service', '    if (!service) { active.store(true);checkBlit(dev,0,1);checkRender(dev,0);return; }\n    if (!dev || !service')
t=t.replace('rc=IOConnectCallScalarMethod(port,20,report,6,nullptr,nullptr);', r'rc=0;fprintf(stderr,"HOST TEST ONLY check %u %u\\n",probeMask,unsigned(ok));')
(tmp/'SurfaceTransfer.h').write_text(t)
t=(Path('tests/gpu/plugin.mm')).read_text().replace('"../../platform/Version.h"','"%s"' % Path('platform/Version.h').resolve()).replace('[cb waitUntilCompleted];','[cb waitUntilCompleted]; [NSThread sleepForTimeInterval:0.01];')
(tmp/'host.mm').write_text(t)

z=(src/'SurfaceRender.h').read_text()
z=z.replace('auto rc=IOConnectCallMethod(channel.load(),11,&color,1,nullptr,0,nullptr,nullptr,ptr,&got);', r'''auto rc=getenv("S29_TEST_BUSY") ? kIOReturnBusy:KERN_SUCCESS;
    for (unsigned k=0;k<n/4;k++) ((uint32_t *)ptr)[k]=word;
    fprintf(stderr,"HOST TEST ONLY mixed %zu %u\n",n,unsigned(rc));''')
a=z.index('        auto rc=IOConnectCallMethod')
b=z.index('        if (rc==kIOReturnBusy',a)
z=z[:a]+'''        auto rc=getenv("S29_TEST_BUSY") ? kIOReturnBusy:KERN_SUCCESS;
        fprintf(stderr,"HOST TEST ONLY render %u %u %u\\n",unsigned(triangle),unsigned(bytes),unsigned(rc));
        for(unsigned k=0;k<bytes/4;k++) {
            const int x=int(k%64)*2-63,y=int(k/64)*2-15;
            ((uint32_t *)pixels)[k]=triangle && y>0 && y<96 && abs(x)*2<y ? 0xffff4020u:word;
        }
'''+z[b:]
z=z.replace('    IOConnectCallScalarMethod(port,13,&ack,1,nullptr,nullptr);','    fprintf(stderr,"HOST TEST ONLY draw %u %u %u %u\\n",unsigned(lib!=nil),unsigned(state!=nil),unsigned(drawDone),unsigned(ok));')
(tmp/'SurfaceRender.h').write_text(z)

z=z.replace('    if (![vs isKind',r'''    fprintf(stderr,"HOST TEST ONLY pipeline source=%u fs=%u vs=%s fs=%s desc=%d samples=%u flags=%u mask=%u fmt=%u\n",unsigned(vs->_library && vs->_library->_s29Source),unsigned(vs->_library==fs->_library),vs->_name.UTF8String,fs->_name.UTF8String,d.vertexDescriptor!=nil,unsigned(d.rasterSampleCount),unsigned(d.rasterizationEnabled),unsigned(d.colorAttachments[0].writeMask),unsigned(d.colorAttachments[0].pixelFormat));
    if (![vs isKind''').replace('    drawDone=false;',r'''    fprintf(stderr,"HOST TEST ONLY candidate pso=%u simple=%u encoder=%s\n",unsigned(state && ((XcmRenderPipeline *)state)->_s29Triangle),unsigned(simple(p)),object_getClassName(enc));
    drawDone=false;''')
(tmp/'SurfaceRender.h').write_text(z)
z=z.replace('dispatch_semaphore_signal(signal);','if (getenv("S29_DELAY")) usleep(1200000);dispatch_semaphore_signal(signal);')
z=z.replace('wrong+=px[i]', 'if (!i && getenv("S29_BAD")) px[i]^=1;wrong+=px[i]')
z=z.replace('    uint64_t ack=ok;',r'''    fprintf(stderr,"HOST TEST ONLY ack=%u timeout=%u mismatch=%u wait=%llu\n",unsigned(ok),unsigned(timeout),wrong,(unsigned long long)elapsed);
    uint64_t ack=ok;''')
(tmp/'SurfaceRender.h').write_text(z)

# The sites report goes to the test's output, without the pause between two.
a='        os_log(OS_LOG_DEFAULT,"SurfaceMetal sites seq=%{public}u part=%{public}u events=%{public}u lost=%{public}u%{public}s",id,part++,total,lost,text.c_str());'
assert z.count(a)==1 and z.count('period=5000000000ull')==1
z=z.replace(a,'        fprintf(stderr,"HOST TEST ONLY sites seq=%u part=%u events=%u lost=%u%s\\n",id,part++,total,lost,text.c_str());').replace('period=5000000000ull','period=0')
(tmp/'SurfaceRender.h').write_text(z)

a='        os_log(OS_LOG_DEFAULT,"SurfaceMetal calls seq=%{public}u lost=%{public}u%{public}s",id,names.lost.load(),calls.c_str());'
assert z.count(a)==1
z=z.replace(a,'        fprintf(stderr,"HOST TEST ONLY calls seq=%u lost=%u%s\\n",id,names.lost.load(),calls.c_str());')
(tmp/'SurfaceRender.h').write_text(z)
