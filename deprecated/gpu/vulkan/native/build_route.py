#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build SurfaceNative_<version>.bundle, the Metal plug-in of the native route.

It is the front end of the CPU plug-in (xnulinux, XnuCpuMetalPlugin.mm at the
revision of ../metal-plugin/build.py), unchanged but for SurfaceRoute.h: where
the kernel admits the process it opens Mesa's Adreno driver over the native
route, otherwise the CPU renderer, as the CPU plug-in does. The bundle
carries the driver (stage0.sh) and, since 27.3-0.0.12, the translation layer
with its bridge (../translator), both for arm64 and arm64e; the Vulkan loader
and the CPU renderer are those of XnuCpuMetal.bundle beside it.

    build_route.py XNULINUX-REPOSITORY XnuCpuMetal.bundle DRIVER TRANSLATOR OUTPUT
"""
import argparse
import hashlib
import plistlib
import runpy
import shutil
import subprocess as sp
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
REV = "4dd4027498bb24ceaf84b9903b94004a89b9d973"
NAME = runpy.run_path(str(HERE.parents[2] / "platform/version.py"))["NATIVE"]


def overlay(src):
    changes = [
        ('static bool xcmTraceOn() {',
         '#include "SurfaceRoute.h"\n#define SURFACE_WATCH_CALLS\n#include "SurfaceWatch.h"\nstatic bool xcmTraceOn() {'),
        # The loader, the bridge and the CPU renderer are the CPU plug-in's; the Adreno driver is this bundle's own.
        ('    std::string loader = contentsDir.empty()',
         '    const std::string surfaceOwn = contentsDir;\n'
         '    if (!contentsDir.empty()) contentsDir += "/../../XnuCpuMetal.bundle/Contents";\n'
         '    std::string loader = contentsDir.empty()'),
        ('    // IOSurfaces read/written by this Metal device must be linear uncompressed rows (WindowServer/QuartzCore).',
         '    // rc15: WindowServer on the native route takes the Adreno driver, as a driver named by XNU_CPU_METAL_DRIVER would be taken.\n'
         '    const surface_native::Route surfaceRoute = customDriver ? surface_native::Route{} : surface_native::choose(surfaceOwn);\n'
         '    if (surfaceRoute.native) { directDylib = surfaceRoute.driver; icdJson.clear(); customDriver = true; useVenus = false; }\n'
         '    // IOSurfaces read/written by this Metal device must be linear uncompressed rows (WindowServer/QuartzCore).'),
        ('    void *directPfn = directDylib.empty() ? nullptr : xcmLoadDirectDriver(directDylib);',
         '    if (surfaceRoute.native) surface_native::cache(cacheDir);\n'
         '    void *directPfn = directDylib.empty() ? nullptr : xcmLoadDirectDriver(directDylib);'),
        ('    if (!dev && useVenus && !forcedBackend && !customDriver && !lvpDylib.empty()) {',
         '    if (surfaceRoute.native) surface_native::opened(dev != nil, xm2v_last_error());\n'
         '    if (dev && (surface_native::tally().on || getenv("SURFACE_ROUTE_CHECK"))) surface_native::layoutCheck((id<MTLDevice>)dev);\n'
         '    if (!dev && surfaceRoute.native && !lvpDylib.empty()) {\n'
         '        configureLavapipeEnv();\n'
         '        void *lvpPfn = xcmLoadDirectDriver(lvpDylib);\n'
         '        dev = xnu_cpu_metal_open_device_direct(loader.c_str(), lvpPfn, lvpIcd.c_str(), cacheDir, port);\n'
         '    }\n'
         '    if (!dev && useVenus && !forcedBackend && !customDriver && !lvpDylib.empty()) {'),
        # 27.3-0.0.8: what macOS's OpenGL renderer needs of the device (SurfaceRoute.h, gl_check.mm).
        ('    if (xcmBridgeSupportsFamily((int64_t)family)) return YES;\n',
         '    if (xcmBridgeSupportsFamily((int64_t)family)) return YES;\n'
         '    if (family >= 1003 && family <= 1007 && surface_native::openGL(__builtin_return_address(0))) return YES;\n'),
        ('static id xcmDev_newCommandQueueMax(id self, SEL, NSUInteger) NS_RETURNS_RETAINED;\n',
         'static id xcmDev_newCommandQueueMax(id self, SEL, NSUInteger) NS_RETURNS_RETAINED;\n'
         '// Each of its contexts makes a queue by a descriptor, whose number of command buffers is advice here as above.\n'
         'static id surfaceNewCommandQueueWithDescriptor(id self, SEL, id) NS_RETURNS_RETAINED;\n'
         'static id surfaceNewCommandQueueWithDescriptor(id self, SEL, id) { return xcmDev_newCommandQueue(self, @selector(newCommandQueue)); }\n'),
        ('            {"supportsFamily:", (IMP)xcmDev_supportsFamily, "B24@0:8q16"},\n',
         '            {"supportsFamily:", (IMP)xcmDev_supportsFamily, "B24@0:8q16"},\n'
         '            {"newCommandQueueWithDescriptor:", (IMP)surfaceNewCommandQueueWithDescriptor, "@24@0:8@16"},\n'),
        # 27.3-0.0.14: how far apart rows must lie for the GPU to read them where they are. With 16, which was the answer
        # for every kind, Core Animation laid textures over images in memory whose rows Turnip does not take, and each was
        # copied whole in every frame. An image over imported pages lies at multiples of 64 bytes, as Core Animation's own do
        # and as UniXNU answers on iOS. With 256, the answer of 27.3-0.0.14, it uploaded most of its small images instead.
        ('static NSUInteger xcmDev_minLinearAlign(id, SEL, MTLPixelFormat) { return 16; }',
         'static NSUInteger xcmDev_minLinearAlign(id, SEL, MTLPixelFormat) { return 64; }\n'
         'static NSUInteger surfaceAlign64(id, SEL) { return 64; }'),
        ('{"linearTextureAlignmentBytes", (IMP)xcmDev_align16,', '{"linearTextureAlignmentBytes", (IMP)surfaceAlign64,'),
        ('{"iosurfaceTextureAlignmentBytes", (IMP)xcmDev_align16,', '{"iosurfaceTextureAlignmentBytes", (IMP)surfaceAlign64,'),
        ('{"iosurfaceReadOnlyTextureAlignmentBytes", (IMP)xcmDev_align16,', '{"iosurfaceReadOnlyTextureAlignmentBytes", (IMP)surfaceAlign64,'),
        ('{"deviceLinearTextureAlignmentBytes", (IMP)xcmDev_align16,', '{"deviceLinearTextureAlignmentBytes", (IMP)surfaceAlign64,'),
        ('{"deviceLinearReadOnlyTextureAlignmentBytes", (IMP)xcmDev_align16,', '{"deviceLinearReadOnlyTextureAlignmentBytes", (IMP)surfaceAlign64,'),
        # 27.3-0.0.14: a picture of a video (two planes of YCbCr) is read on its surface's own pages, like any other surface.
        # It was copied into a buffer first, and its planes out of that buffer in every frame: 24 MiB for one of 4K, two
        # thirds of all that 27.3-0.0.13 copied on the Surface.
        ('            Xm2vBuffer *bh = (rootBase && allocSz > 0)\n',
         '            const size_t surfacePage = (size_t)getpagesize();\n'
         '            uint64_t surfaceAt = 0;\n'
         '            XcmBuffer *surfacePages = rootBase && allocSz > 0 && !((uintptr_t)rootBase & (surfacePage - 1))\n'
         '                ? xcmSurfaceBacking(self, surface, (uint8_t *)rootBase, (allocSz + surfacePage - 1) & ~(surfacePage - 1), &surfaceAt) : nil;\n'
         '            Xm2vBuffer *bh = surfacePages ? surfacePages->_handle : (rootBase && allocSz > 0)\n'),
        ('                XcmBuffer *backingBuf = [[XcmBuffer alloc] initWithHandle:bh device:self options:MTLResourceStorageModeShared];\n',
         '                XcmBuffer *backingBuf = surfacePages ?: [[XcmBuffer alloc] initWithHandle:bh device:self options:MTLResourceStorageModeShared];\n'),
        ('                        tex->_iosurfaceIsYCbCrBacking = YES;\n',
         '                        tex->_iosurfaceIsYCbCrBacking = !surfacePages;\n'
         '                        tex->_iosurfaceInPlace = surfacePages != nil;\n'),
        # rc19: what the process holds in textures (SurfaceRoute.h).
        ('@interface XcmTexture : XcmObject {\n@public\n',
         '@interface XcmTexture : XcmObject {\n@public\n    unsigned _surfaceKind;\n    unsigned long long _surfaceBytes;\n'),
        ('        _swizzle = desc.swizzle;\n        _options = desc.resourceOptions;\n',
         '        _swizzle = desc.swizzle;\n        _options = desc.resourceOptions;\n'
         '        _surfaceKind = surface_native::kindOf((unsigned long)desc.resourceOptions);\n'
         '        _surfaceBytes = surface_native::textureBytes((unsigned long)desc.pixelFormat, desc.width, desc.height, desc.depth,\n'
         '                                                     desc.mipmapLevelCount, desc.sampleCount, desc.arrayLength);\n'
         '        surface_native::texture(1, _surfaceKind, _surfaceBytes);\n'),
        ('    if (_handle) { xm2v_texture_release(_handle); _handle = nullptr; }\n',
         '    surface_native::texture(-1, _surfaceKind, _surfaceBytes);\n'
         '    if (_handle) { xm2v_texture_release(_handle); _handle = nullptr; }\n'),
        ('    XcmTexture *view = [[XcmTexture alloc] initWithHandle:vh device:_device descriptor:desc];',
         '    surface_native::hint() = surface_native::Borrowed + 1;\n'
         '    XcmTexture *view = [[XcmTexture alloc] initWithHandle:vh device:_device descriptor:desc];'),
        ('XcmTexture *tex = [[XcmTexture alloc] initWithHandle:t device:_device descriptor:desc];',
         'surface_native::hint() = surface_native::Borrowed + 1; XcmTexture *tex = [[XcmTexture alloc] initWithHandle:t device:_device descriptor:desc];', 2),
        ('XcmTexture *tex = [[XcmTexture alloc] initWithHandle:t device:self descriptor:copy];',
         'surface_native::hint() = surface_native::Surface + 1; XcmTexture *tex = [[XcmTexture alloc] initWithHandle:t device:self descriptor:copy];', 2),
        ('(unsigned long)desc.mipmapLevelCount, (unsigned long)desc.usage, (unsigned long)desc.resourceOptions, err);\n',
         '(unsigned long)desc.mipmapLevelCount, (unsigned long)desc.usage, (unsigned long)desc.resourceOptions, err);\n'
         '        surface_native::report("one could not be made");\n'),
    ]
    for old, new, *count in changes:
        if src.count(old) != (count[0] if count else 1):
            raise ValueError("unexpected xnulinux front end: " + old[:60])
        src = src.replace(old, new)
    return src.replace("XnuCpuMetalDevice", NAME+"Device")


def build(repo, cpu, driver, translator, output):
    if cpu.name != "XnuCpuMetal.bundle" or output.name != NAME+".bundle" or output.exists():
        raise ValueError("expected the CPU bundle and a new " + NAME + ".bundle")
    sp.run(["codesign", "--verify", "--strict", cpu], check=True)
    for library in (driver, translator):
        if sp.run(["lipo", "-archs", library], check=True, capture_output=True, text=True).stdout.split() != ["arm64", "arm64e"]:
            raise ValueError(library.name + " must hold arm64 and arm64e")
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
        (bundle/"Contents/Frameworks").mkdir()
        meta = plistlib.loads((bits/"Info.plist").read_bytes())
        meta.update(CFBundleIdentifier="org.surfacedarwin."+NAME, CFBundleExecutable=NAME,
                    CFBundleName=NAME, NSPrincipalClass=NAME+"Device", CFBundlePrincipalClass=NAME+"Device")
        (bundle/"Contents/Info.plist").write_bytes(plistlib.dumps(meta))
        for arch in ("arm64", "arm64e"):
            sp.run(["/usr/bin/clang++", "-arch", arch, "-mmacosx-version-min=27.0", "-bundle",
                    "-O2", "-std=c++20", "-fobjc-arc", "-isysroot", sdk,
                    "-ffile-prefix-map="+str(HERE)+"=.", "-ffile-prefix-map="+str(p)+"=.",
                    "-F"+str(sdk/"System/Library/PrivateFrameworks"), "-I", HERE, "-I",
                    src/"xnu-m2v-bridge/include", frontend, translator,
                    "-Wl,-rpath,@loader_path/../Frameworks",
                    "-framework", "Foundation", "-framework", "Metal", "-framework", "IOKit",
                    "-framework", "IOSurface", "-framework", "IOGPU", "-o", p/arch], check=True)
        sp.run(["lipo", "-create", p/"arm64", p/"arm64e", "-output", exe], check=True)
        inside = [bundle/"Contents/Frameworks/libvulkan_freedreno.dylib", bundle/"Contents/Frameworks/libxnu_m2v.dylib"]
        for library, place in zip((driver, translator), inside):
            shutil.copyfile(library, place)
        # The debugging symbols name the directories they were built in: no file keeps them.
        for built in (exe, *inside):
            sp.run(["strip", "-S", built], check=True, stderr=sp.DEVNULL)
        for part in (*inside, bundle):
            sp.run(["codesign", "-f", "-s", "-", "--timestamp=none", part], check=True)
        sp.run(["codesign", "--verify", "--strict", "--deep", "--all-architectures", bundle], check=True)
        for f in (exe, *inside):
            if b"/Users/" in f.read_bytes():
                raise ValueError("a path of this machine in " + f.name)
        print(NAME, hashlib.sha256(exe.read_bytes()).hexdigest())
        bundle.rename(output)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    for arg in ("xnulinux", "cpu", "driver", "translator", "output"):
        ap.add_argument(arg, type=Path)
    opts = ap.parse_args()
    build(opts.xnulinux, opts.cpu, opts.driver, opts.translator, opts.output)
