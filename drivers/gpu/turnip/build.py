#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026 @hane.fly: the steps and their order follow build.py of AetherMetal 78ef592, which runs upstream's
# build scripts on a Mac for iOS. Here they build for macOS and for the Surface's Adreno X2-85.
"""TurnipMetal (the commit of pin.toml) for the Adreno X2-85, built on this Mac.

  build.py tree             upstream at the pin with patches/, and its Mesa with upstream's series
  build.py backend          Turnip three times: for this Mac, which compiles the built-in shaders, and for arm64e the
                            shader compiler's and the driver's
  build.py llvm             LLVM's bitcode reader for arm64e
  build.py compiler         the shader compiler plug-in
  build.py driver           out/TurnipMetal.bundle and out/TurnipMetal.json
  build.py all              those five in this order
  build.py programs         upstream's programs for the device (metal-conformance, metal-bench, metal-rays) in out/programs,
                            and out/SurfaceTurnip.app, which runs them on the Surface; not
                            part of "all"
  build.py test [NAME...]   upstream's tools/test in the patched tree
  build.py rings            upstream's kernel cases on the four rings of the hardware driver (pin.toml [hardware] with
                            hardware/series, in work/hw), and tests/gpu/turnip_context.cpp; not part of "all"
  build.py kernel           the core of kernel/ and those rings as objects for the Surface's kernel, in work/kernel
                            (kernel_objects.py); needs the container the Surface's kernel is built in; not part of "all"
  build.py microcode        the command processor's own program (gen80100_sqe.fw in $SURFACE_M7_FIRMWARE) in Mesa's emulator, with the
                            Surface's own packet and list (microcode.c), and its listing for reading, which stays in work/;
                            needs "backend" or $MESA_SOURCE; not part of "all"
  build.py sources          only brings the two trees to that container, with the stamp that has kernel/collection.py build
                            them into the kernel collection (scripts/release/kernel.sh); not part of "all"

Everything is under build/surface-m7/turnipmetal: src/TurnipMetal is a clone of upstream, src/onepluspad-2pro-macos one of the
hardware driver (its GPU folder is enough: a clone without blobs, checked out sparsely), inputs/git/mesa a repository with
the Mesa of its pins/mesa.lock.toml, inputs/ has the three LLVM archives of its pins/metal-compiler.lock.toml. Nothing here
uses the network. Upstream builds on x86_64 Linux in a container; its scripts are used as they are, and what names that
container (its paths, ccache, rcodesign) is given here. Environment: JOBS (8)."""
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import re
import runpy
import shlex
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
BASE = ROOT / 'build/surface-m7/turnipmetal'
VENV = ROOT / 'build/surface-m7/desktop-r11/venv/bin'     # meson, ninja, cmake, mako and a Python with tomllib
if sys.version_info < (3, 11):
    os.execv(VENV / 'python3', [str(VENV / 'python3'), *sys.argv])
import tomllib

PINS = tomllib.loads((HERE / 'pin.toml').read_text())
PIN, HARDWARE = PINS['turnipmetal'], PINS['hardware']
UPSTREAM, TREE, INPUTS, WORK, OUT = BASE / 'src/TurnipMetal', BASE / 'work/tm', BASE / 'inputs', BASE / 'work', BASE / 'out'
MESA = WORK / 'backend/mesa'
HWSOURCE, HWTREE = BASE / 'src/onepluspad-2pro-macos', WORK / 'hw'    # the hardware driver: a clone, and its GPU folder with hardware/
TOOLS = WORK / 'toolchain/bin'                             # Xcode's tools by the names upstream's scripts call
LD = '/usr/bin/ld'
JOBS = os.environ.get('JOBS', '8')
DEPLOYMENT = '26.0'                                        # upstream's, of the compiler and the driver
sys.dont_write_bytecode = True


def run(*args, **kwargs):
    return subprocess.run([str(a) for a in args], check=True, **kwargs)


def ask(*args):
    return run(*args, capture_output=True, text=True).stdout.strip()


def find_sdk():
    """Upstream builds with the macOS SDK of Xcode 26.1, and driver/MetalSPI.h declares what that SDK lacks. The SDK of macOS 27 has
    some of it itself, in other words, so the newest SDK of macOS 26 that this Mac has is taken: MACOS_SDK names another."""
    if named := os.environ.get('MACOS_SDK'):
        return Path(named).resolve()
    places = [Path(ask('xcode-select', '-p')) / 'Platforms/MacOSX.platform/Developer/SDKs', Path('/Library/Developer/CommandLineTools/SDKs')]
    found = [sdk for place in places for sdk in place.glob('MacOSX26.*.sdk')]
    if not found:
        sys.exit('no SDK of macOS 26 here (MacOSX26.*.sdk, in Xcode or the Command Line Tools): name one with MACOS_SDK')
    return max(found, key=lambda sdk: [int(n) for n in re.findall(r'\d+', sdk.name)]).resolve()


SDK = find_sdk()
SDK_VERSION = json.loads((SDK / 'SDKSettings.json').read_text())['Version']
TARGET = ['-target', f'arm64e-apple-macos{DEPLOYMENT}', '-isysroot', str(SDK), '-fstack-protector-strong']


def environment():
    TOOLS.mkdir(parents=True, exist_ok=True)
    for name, tool in (('clang', 'clang'), ('clang++', 'clang++'), ('llvm-nm', 'llvm-nm'), ('llvm-ar', 'ar'), ('llvm-ranlib', 'ranlib'),
                       ('llvm-objdump', 'llvm-objdump')):
        link, real = TOOLS / name, ask('xcrun', '-f', tool)
        if not link.is_symlink() or os.readlink(link) != real:
            link.unlink(missing_ok=True)
            link.symlink_to(real)
    # Apple's bison is 2.3, older than Mesa's two grammars are written for.
    shim = TOOLS / 'bison'
    shim.unlink(missing_ok=True)
    if int(re.search(r'(\d+)\.', ask('/usr/bin/bison', '--version'))[1]) < 3:
        shim.write_text(f'#!/bin/sh\nexec /usr/bin/python3 {shlex.quote(str(HERE / "bison23.py"))} "$@"\n')
        shim.chmod(0o755)
    compiler = ask(TOOLS / 'clang', '--version').split('\n')[0]
    # SDKROOT: the toolchain's own clang, which TOOLS names, knows no SDK by itself as /usr/bin/clang does.
    os.environ.update(PATH=f'{TOOLS}:{VENV}:{os.environ["PATH"]}', LC_ALL='C', PYTHONDONTWRITEBYTECODE='1', MACOS_SDK=str(SDK),
                      SDKROOT=str(SDK), TOOLCHAIN=f'{compiler} SDK {SDK_VERSION}', JOBS=JOBS, NINJA_STATUS='[%f/%t] ')
    for name in ('CFLAGS', 'CXXFLAGS', 'CPPFLAGS', 'LDFLAGS', 'CC', 'CXX'):
        os.environ.pop(name, None)
    OUT.mkdir(parents=True, exist_ok=True)


def patches(folder='patches'):
    series = HERE / folder / 'series'
    return [series.parent / line for line in series.read_text().split('\n') if line and not line.startswith('#')]


def patched():
    """Upstream at the pin, its part for the kernel at the pin of that, with our patches. A tree with other changes is left alone: they
    may be a patch in the making."""
    for commit in (PIN['commit'], PIN['kernel']):
        run('git', '-C', UPSTREAM, 'cat-file', '-e', commit + '^{commit}')
    if not TREE.is_dir():
        run('git', '-C', UPSTREAM, 'worktree', 'add', '-q', '--detach', TREE, PIN['commit'])
    stamp, wanted = WORK / 'tm.series', PIN['commit'] + PIN['kernel'] + ''.join(p.read_text() for p in patches())
    applied = WORK / 'tm.applied'                          # what the tree differed by right after the last series went on

    def changes():
        return ask('git', '-C', TREE, 'status', '--porcelain') + ask('git', '-C', TREE, 'diff')

    if not stamp.is_file() or stamp.read_text() != wanted:
        if changes() not in ('', applied.read_text() if applied.is_file() else ''):
            sys.exit(f'{TREE} has changes that patches/ does not account for: make them a patch, or check the tree out again')
        run('git', '-C', TREE, 'checkout', '-q', '-f', '--detach', PIN['commit'])
        run('git', '-C', TREE, 'clean', '-fdq')            # the files that a patch of the last series brought
        run('git', '-C', TREE, 'checkout', '-q', PIN['kernel'], '--', 'kernel', 'tests/kernel')
        (TREE / 'VERSION').unlink(missing_ok=True)         # where a disk does not tell capitals apart, it is C++'s <version> to the tests
        for patch in patches():
            run('git', '-C', TREE, 'apply', '--whitespace=nowarn', patch)
        applied.write_text(changes())
        stamp.write_text(wanted)


def tree():
    """And Mesa for it."""
    patched()
    MESA.parent.mkdir(parents=True, exist_ok=True)
    upstream()['backend'].prepare(INPUTS / 'git/mesa', MESA)


def hardware():
    """The GPU folder of the hardware driver at its pin with hardware/series, in work/hw: a repository of its own, so that a change
    there shows as a diff. One with other changes is left alone."""
    commit, series = HARDWARE['commit'], patches('hardware')
    stamp, wanted, applied = WORK / 'hw.series', commit + ''.join(p.read_text() for p in series), WORK / 'hw.applied'

    def changes():
        return ask('git', '-C', HWTREE, 'status', '--porcelain') + ask('git', '-C', HWTREE, 'diff')

    if HWTREE.is_dir() and stamp.is_file() and stamp.read_text() == wanted:
        return
    if HWTREE.is_dir():
        if changes() not in ('', applied.read_text() if applied.is_file() else ''):
            sys.exit(f'{HWTREE} has changes that hardware/ does not account for: make them a patch, or remove the folder')
        shutil.rmtree(HWTREE)
    run('git', '-C', HWSOURCE, 'cat-file', '-e', commit + '^{commit}')
    HWTREE.mkdir(parents=True)
    packed = subprocess.run(['git', '-C', str(HWSOURCE), 'archive', commit, HARDWARE['folder']], check=True, capture_output=True).stdout
    run('tar', '-x', '-C', HWTREE, '--strip-components', str(len(Path(HARDWARE['folder']).parts)), input=packed)
    run('git', '-C', HWTREE, 'init', '-q')
    run('git', '-C', HWTREE, 'add', '-A')
    run('git', '-C', HWTREE, '-c', 'user.name=build', '-c', 'user.email=build@localhost', 'commit', '-q', '-m', f"{HARDWARE['folder']} at {commit}")
    for patch in series:
        run('git', '-C', HWTREE, 'apply', '--whitespace=nowarn', patch)
    applied.write_text(changes())
    stamp.write_text(wanted)


def upstream():
    """Upstream's three build scripts as modules, told where things are on this Mac."""
    if 'metal_backend' not in sys.modules:
        sys.path.insert(0, str(TREE / 'tools'))
        import metal_backend, metal_compiler, metal_driver
        for module in (metal_backend, metal_compiler, metal_driver):
            module.LLVM = TOOLS
        metal_backend.LINKER = metal_compiler.LINKER = metal_driver.LD = LD
        metal_backend.Build, metal_backend.darwin_cross = mac_build(metal_backend.Build), cross
        metal_compiler.ROOT, metal_compiler.TURNIP = WORK / 'compiler', WORK / 'backend/compiler'
        metal_driver.SDK_VERSION = SDK_VERSION
    return {name: sys.modules['metal_' + name] for name in ('backend', 'compiler', 'driver')}


def mac_build(base):
    class Build(base):
        """Apple's names have a leading underscore in this Mac's own objects too, and its nm and ar are the toolchain's."""

        def __init__(self, tree, directory, options, cross=None, jobs='6'):
            super().__init__(tree, directory, options, cross, jobs)
            self.nm, self.ar, self.prefix = TOOLS / 'llvm-nm', TOOLS / 'llvm-ar', '_'

    return Build


def cross(output, sdk):
    """Upstream's darwin_cross with this Mac's tools and without ccache. A Mac runs no arm64e program of its own, so Meson is told that
    this is a cross build."""
    flags = ['-target', 'arm64e-apple-macos14.0', '-isysroot', str(sdk), '-fstack-protector-strong']
    text = '[binaries]\n' + ''.join(f"{key} = ['{TOOLS / tool}']\n" for key, tool in (('c', 'clang'), ('cpp', 'clang++'), ('objc', 'clang')))
    text += f"ar = '{TOOLS / 'llvm-ar'}'\npkg-config = '/usr/bin/false'\n"
    text += "[host_machine]\nsystem = 'darwin'\ncpu_family = 'aarch64'\ncpu = 'arm64'\nendian = 'little'\n"
    text += '[properties]\nneeds_exe_wrapper = true\n[built-in options]\n'
    text += ''.join(f'{key}_args = {flags!r}\n{key}_link_args = {[*flags, "--ld-path=" + LD]!r}\n' for key in ('c', 'cpp', 'objc'))
    file = output / 'darwin.cross'
    if not file.is_file() or file.read_text() != text:
        file.write_text(text)
    return file


def backend():
    upstream()['backend'].build(MESA, WORK / 'backend', sdk=SDK, jobs=JOBS)


def llvm_sources():
    directory = WORK / 'compiler/llvm'
    directory.mkdir(parents=True, exist_ok=True)
    runpy.run_path(str(TREE / 'tools/build'))['unpack_llvm'](INPUTS, directory)      # checks the archives against upstream's pins
    return directory / 'llvm'


def llvm_host(*targets):
    """LLVM of the pinned version for this Mac: the generator of its tables must be of its sources' own version."""
    build = WORK / 'llvm-host'
    if not (build / 'build.ninja').is_file():
        run('cmake', '-G', 'Ninja', '-S', llvm_sources(), '-B', build, '-DCMAKE_BUILD_TYPE=MinSizeRel', '-DLLVM_TARGETS_TO_BUILD=',
            *(f'-DLLVM_{n}=OFF' for n in ('INCLUDE_TESTS', 'INCLUDE_BENCHMARKS', 'INCLUDE_EXAMPLES', 'ENABLE_ZSTD', 'ENABLE_ZLIB', 'ENABLE_LIBXML2')),
            stdout=subprocess.DEVNULL)
    run('ninja', '-C', build, '-j' + JOBS, *targets)
    return build


def llvm():
    mc = upstream()['compiler']
    build, flags = WORK / 'compiler/llvm-build', shlex.join(TARGET)
    tables = llvm_host('llvm-tblgen') / 'bin/llvm-tblgen'
    wanted = dict(
        CMAKE_SYSTEM_NAME='Darwin', CMAKE_SYSTEM_PROCESSOR='arm64', CMAKE_OSX_SYSROOT=SDK, CMAKE_BUILD_TYPE='MinSizeRel',
        CMAKE_C_COMPILER=TOOLS / 'clang', CMAKE_CXX_COMPILER=TOOLS / 'clang++', CMAKE_ASM_COMPILER=TOOLS / 'clang', CMAKE_AR=TOOLS / 'llvm-ar',
        CMAKE_RANLIB=TOOLS / 'llvm-ranlib', CMAKE_C_FLAGS=flags, CMAKE_CXX_FLAGS=flags, CMAKE_TRY_COMPILE_TARGET_TYPE='STATIC_LIBRARY',
        LLVM_NATIVE_TOOL_DIR=tables.parent, LLVM_TABLEGEN=tables, LLVM_HOST_TRIPLE='arm64e-apple-darwin25', LLVM_TARGETS_TO_BUILD='',
        **{'LLVM_' + n: 'OFF' for n in (
            'BUILD_TOOLS', 'INCLUDE_TESTS', 'INCLUDE_UTILS', 'INCLUDE_EXAMPLES', 'INCLUDE_BENCHMARKS', 'INCLUDE_DOCS', 'ENABLE_ZLIB', 'ENABLE_ZSTD',
            'ENABLE_LIBXML2', 'ENABLE_LIBEDIT', 'ENABLE_LIBPFM', 'ENABLE_ASSERTIONS', 'ENABLE_CRASH_OVERRIDES', 'ENABLE_BACKTRACES')})
    stamp, text = build / 'options', '\n'.join([os.environ['TOOLCHAIN'], *(f'{k}={v}' for k, v in wanted.items())])
    if not stamp.is_file() or stamp.read_text() != text:
        shutil.rmtree(build, ignore_errors=True)
        build.mkdir(parents=True)
        run('cmake', '-G', 'Ninja', '-S', llvm_sources(), '-B', build, *(f'-D{k}={v}' for k, v in wanted.items()), stdout=subprocess.DEVNULL)
        stamp.write_text(text)
    run('ninja', '-C', build, '-j' + JOBS, *('LLVM' + n for n in mc.LLVM_LIBRARIES))


def units(sources, objects, flags):
    """Each source to an object of its name, JOBS at a time."""
    from concurrent.futures import ThreadPoolExecutor
    objects.mkdir(parents=True, exist_ok=True)

    def one(source):
        target = objects / (source.stem + '.o')
        return target, subprocess.run([str(a) for a in (TOOLS / 'clang++', *flags, '-c', source, '-o', target)]).returncode

    with ThreadPoolExecutor(int(JOBS)) as pool:
        made = list(pool.map(one, sources))
    if any(code for _, code in made):
        sys.exit(1)
    return [target for target, _ in made]


def compiler():
    mc = upstream()['compiler']
    root, turnip = mc.ROOT, mc.TURNIP
    includes = [f'-isystem{root / "llvm/llvm/include"}', f'-isystem{root / "llvm-build/include"}']
    flags = [*TARGET, '-std=c++20', '-O2', '-fno-rtti', '-fvisibility=hidden', *mc.WARNINGS, *(turnip / 'flags').read_text().split('\n')[:-1], *includes]
    objects = units(sorted((TREE / 'compiler').glob('*.cpp')), root / 'objects', flags)
    product = root / 'libMetalCompiler.dylib'
    run(LD, '-dylib', '-arch', 'arm64e', '-platform_version', 'macos', DEPLOYMENT, SDK_VERSION, '-syslibroot', SDK, '-dead_strip', '-S', '-x',
        '-install_name', '@rpath/' + product.name, '-exported_symbol', '_MTLCompiler*', '-o', product, *objects, turnip / 'libturnip.a',
        *(root / f'llvm-build/lib/libLLVM{n}.a' for n in mc.LLVM_LIBRARIES), '-lc++', '-lz', '-lSystem')
    print(product, product.stat().st_size)


def digest(file):
    return hashlib.sha256(file.read_bytes()).hexdigest()


def numbered():
    """The driver's files as they are known under its number: driver.sums, in the form of shasum."""
    return {name: value for value, name in (line.split(None, 1) for line in (HERE / 'driver.sums').read_text().splitlines())}


def driver():
    """Upstream's compile and link, and its bundle signed ad hoc by codesign where the container has rcodesign."""
    md, mb = upstream()['driver'], upstream()['backend']
    work, plugin = WORK / 'driver', WORK / 'compiler/libMetalCompiler.dylib'
    objects = md.compile_units(MESA / 'include', work / 'objects')
    executable = work / 'TurnipMetal'
    md.link(objects, [WORK / 'backend/driver/libadreno.a'], work / 'frameworks', executable, '-S')
    bundle = OUT / 'TurnipMetal.bundle'
    shutil.rmtree(bundle, ignore_errors=True)
    contents, resources = bundle / 'Contents', bundle / 'Contents/Resources'
    (contents / 'MacOS').mkdir(parents=True)
    resources.mkdir()
    shutil.copyfile(TREE / 'driver/Info.plist', contents / 'Info.plist')
    shutil.copyfile(executable, contents / 'MacOS/TurnipMetal')
    (contents / 'MacOS/TurnipMetal').chmod(0o755)
    shutil.copyfile(plugin, resources / 'libAdrenoCompiler.dylib')
    (resources / 'libAdrenoCompiler.dylib').chmod(0o755)
    (resources / 'compiler.identity').write_bytes(md.compiler_identity(plugin))
    run('/usr/bin/codesign', '-f', '-s', '-', resources / 'libAdrenoCompiler.dylib')
    run('/usr/bin/codesign', '-f', '-s', '-', bundle)
    record = {
        'turnipmetal': PIN['commit'], 'kernel': PIN['kernel'], 'patches': [p.name for p in patches()], 'mesa': mb.PIN['commit'],
        'chips': re.findall(r'\b0x44\w+', (TREE / 'shader_abi.h').read_text()),
        'gpu_abi': int(re.search(r'GpuAbiVersion = (\d+)', (TREE / 'gpu_abi.h').read_text())[1]),
        'toolchain': os.environ['TOOLCHAIN'],
        'files': {str(file.relative_to(bundle)): digest(file) for file in sorted(bundle.rglob('*')) if file.is_file()}}
    (OUT / 'TurnipMetal.json').write_text(json.dumps(record, indent=2) + '\n')
    if record['files'] != numbered():
        print('These are not the files of SURFACE_DRIVER_ID (platform/Version.h). To put them on the Surface, give them the number of the version '
              'that brings them, and their sums to driver.sums: (cd TurnipMetal.bundle && find Contents -type f | LC_ALL=C sort | xargs shasum -a 256)')
    print(bundle, sum(f.stat().st_size for f in bundle.rglob('*') if f.is_file()))


def programs():
    """Upstream's tools/metal_programs.py with this Mac's tools, and codesign where the container has rcodesign. Then the Surface's own
    SurfaceTurnip.app (tool.m) around them."""
    sys.path.insert(0, str(TREE / 'tools'))
    import metal_programs as mp
    mp.CLANG, mp.LD, mp.SDK = str(TOOLS / 'clang++'), LD, SDK
    mp.run = lambda *args: run('/usr/bin/codesign', '-f', '-s', '-', args[-1]) if args[0] == 'rcodesign' else run(*args)
    work, out = WORK / 'programs', OUT / 'programs'
    argv, sys.argv = sys.argv, [str(TREE / 'tools/metal_programs.py'), str(work)]
    try:
        mp.main()
    finally:
        sys.argv = argv
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    for name in mp.PROGRAMS:
        shutil.copyfile(work / name, out / name)
        (out / name).chmod(0o755)
        run('/usr/bin/codesign', '--verify', '--strict', out / name)
    version = runpy.run_path(str(ROOT / 'platform/version.py'))
    app = OUT / 'SurfaceTurnip.app'
    shutil.rmtree(app, ignore_errors=True)
    contents = app / 'Contents'
    (contents / 'MacOS').mkdir(parents=True)
    (contents / 'Resources').mkdir()
    run('xcrun', 'clang', '-arch', 'arm64', '-mmacosx-version-min=27.0', '-Wall', '-Wextra', '-Werror', '-O2', '-fobjc-arc',
        f'-DSURFACE_VERSION="{version["VERSION"]}"', f'-DSURFACE_DRIVER_ID="{version["DRIVER"]}"', '-framework', 'Cocoa', '-framework', 'IOKit', HERE / 'tool.m', '-o', contents / 'MacOS/SurfaceTurnip')
    for name in ('metal-conformance', 'metal-bench'):
        shutil.copyfile(out / name, contents / 'Resources' / name)
        (contents / 'Resources' / name).chmod(0o755)
    import plistlib
    (contents / 'Info.plist').write_bytes(plistlib.dumps(dict(
        CFBundleIdentifier='local.surface.turnip', CFBundleName='SurfaceTurnip', CFBundleExecutable='SurfaceTurnip', CFBundlePackageType='APPL',
        CFBundleVersion=str(version['REVISION']), CFBundleShortVersionString=version['VERSION'], NSHighResolutionCapable=True,
        NSPrincipalClass='NSApplication', LSMinimumSystemVersion='27.0')))
    for name in ('metal-conformance', 'metal-bench'):
        run('/usr/bin/codesign', '-f', '-s', '-', contents / 'Resources' / name)
    run('/usr/bin/codesign', '-f', '-s', '-', app)
    run('/usr/bin/codesign', '--verify', '--deep', '--strict', app)
    print(app, sum(f.stat().st_size for f in app.rglob('*') if f.is_file()))


def test(names):
    """tools/test, with what it would look for or fetch itself. driver-contract reads Metal's protocols from a dyld shared cache:
    MACOS_SHARED_CACHE names the directory of the Surface's macOS, and without it this Mac's own is taken, which may be another version."""
    built = OUT / 'TurnipMetal.bundle/Contents/MacOS/TurnipMetal'
    cache = Path(os.environ.get('MACOS_SHARED_CACHE', '/System/Volumes/Preboot/Cryptexes/OS/System/Library/dyld'))
    # The backend's test stops at the first undefined behaviour, and Apple's clang finds one in Mesa that upstream's host compiler
    # does not look for: ubsan-darwin.supp. The file's name is quoted, as the options end at a blank.
    extra = {'METAL_MESA_SOURCE': INPUTS / 'git/mesa', **({'METAL_DRIVER': built} if built.is_file() else {}),
             **({'MACOS_SHARED_CACHE': cache} if (cache / 'dyld_shared_cache_arm64e').is_file() else {}),
             'UBSAN_OPTIONS': f"halt_on_error=1:suppressions='{HERE / 'ubsan-darwin.supp'}'"}
    return subprocess.run([sys.executable, TREE / 'tools/test', *names], env={**os.environ, **{k: str(v) for k, v in extra.items()}}).returncode


# What of the hardware driver the Surface uses: its rings, its SMMU contexts and the list of registers for a switch.
HARDWARE_UNITS = ('A830Rings', 'NativeAdrenoRing', 'NativeAdrenoSmmuContext', 'NativeAdrenoGmuContext', 'NativeAdrenoGpuContext', 'NativeAdrenoPwrup')


def rings(page=4096):
    """Upstream's kernel cases on the hardware driver's four rings: tests/host-tests.toml's "kernel" with the driver's model of the
    command processor (adreno830/tests/GpuMachine.h) in front of tests/kernel/fake, as docs/PORTING.md says. And this project's
    own cases: tests/gpu/turnip_context.cpp, the GPU's address space as hardware/series lays it out, and tests/gpu/turnip_start.cpp,
    the Surface's start (SurfaceTurnip.cpp) on a model of its registers, one case to a run. PAGE: the processor's, 4096 or 16384
    (kernel/patches/surface-desktop/0038)."""
    out, core, driver = WORK / f'rings-{page}', TREE / 'kernel', HWTREE / 'adreno830'
    shutil.rmtree(out, ignore_errors=True)
    for header in ('IOKit/IOTypes.h', 'IOKit/IOReturn.h', 'IOKit/IOLib.h', 'IOKit/IOBufferMemoryDescriptor.h', 'libkern/c++/OSObject.h'):
        (out / 'host' / header).parent.mkdir(parents=True, exist_ok=True)
        (out / 'host' / header).write_text('#include "GpuHost.h"\n')
    (out / 'obj').mkdir()
    folders = (driver / 'tests', driver, HWTREE / 'kits/AdrenoPM4', TREE / 'tests/kernel', core, core / 'ArmSmmu4K', TREE, HERE)
    flags = ['-O1', '-DGPU_HOST_TEST', f'-DGPU_CPU_PAGE={page}', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
             '-isystem', out / 'host', *(flag for folder in folders for flag in ('-I', folder))]
    sources = [*sorted((core / 'ArmSmmu4K').glob('*.c')), HWTREE / 'kits/AdrenoPM4/AdrenoPM4.c',
               *(core / f'Gpu{name}.cpp' for name in ('Device', 'Memory', 'Price', 'Residency', 'Scheduler', 'Space', 'SurfaceCache')),
               TREE / 'tests/kernel/HostSched.cpp',
               *(driver / f'{name}.cpp' for name in HARDWARE_UNITS)]
    objects = [out / 'obj' / (source.stem + '.o') for source in sources]
    start = out / 'obj/SurfaceTurnip.o'

    def compiled(source, made):
        run(*(('cc', '-std=c11') if source.suffix == '.c' else ('c++', '-std=c++23')), *flags, '-c', source, '-o', made)
    cases = {'turnip_start': ('privileged', 'ring', 'plain', 'keeps', 'no-walk', 'no-route', 'stuck', 'refused', 'blind', 'every', 'never', 'listed', 'hidden', 'framed',
                              'heard', 'deaf', 'storm', 'held', 'unwired', 'masked', 'hung', 'largest', 'naps',
                              'heard-off', 'deaf-off', 'storm-off', 'held-off', 'masked-off', 'hung-off', 'slow-off')}
    tests = (TREE / 'tests/kernel/gpu-device.cpp', TREE / 'tests/kernel/sparse-memory.cpp', ROOT / 'tests/gpu/turnip_context.cpp',
             ROOT / 'tests/gpu/turnip_start.cpp', ROOT / 'tests/gpu/price.cpp', ROOT / 'tests/gpu/enter.cpp',
             ROOT / 'tests/gpu/numbers.cpp')

    def linked(test):
        run('c++', '-std=c++23', *flags, out / 'obj' / f'{test.stem}.o', *objects, *([start] if test.stem in cases else []), '-pthread',
            '-o', out / test.stem)

    def passed(test, case):
        ended = subprocess.run([out / test.stem, *([case] if case else [])], env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'},
                               capture_output=True, text=True)
        print(ended.stdout + ended.stderr, end='', flush=True)
        return ended.returncode

    # The compiler and the cases side by side; a failure of either raises here or counts below.
    with concurrent.futures.ThreadPoolExecutor(int(JOBS)) as pool:
        list(pool.map(compiled, [*sources, HERE / 'SurfaceTurnip.cpp', *tests],
                      [*objects, start, *(out / 'obj' / f'{test.stem}.o' for test in tests)]))
        list(pool.map(linked, tests))
        ours = list(pool.map(lambda one: passed(*one), [(test, case) for test in tests[2:] for case in cases.get(test.stem, (None,))]))
    # Upstream's two by themselves: on a busy machine a delayed call of sparse-memory's can come after the model it belongs to is gone.
    return any([*ours, *(passed(test, None) for test in tests[:2])])


def container():
    own = ROOT / 'build/container'                         # of this worktree alone (scripts/release/env.sh)
    wanted = own.read_text().strip() if own.exists() else None
    name = ask('docker', 'ps', '--filter', f'name=^{wanted}$' if own.exists() else 'name=surface-k27', '--format', '{{.Names}}')
    if own.exists() and (not wanted or name != wanted):
        sys.exit(f'the container {wanted} of build/container is not running')
    if not own.exists() and (not name.startswith('surface-k27-2076-') or '\n' in name):
        sys.exit('the container of kernel/prepare-linux.py is not running')
    inside = lambda *args, **kwargs: run('docker', 'exec', '-i', '-w', '/project', '-e', 'X1E_KC_PROFILE=26C60', name, 'bash', '-c',
                                         'export PATH=/usr/lib/llvm-21/bin:$PATH; exec "$@"', '--', *args, **kwargs)
    return name, inside


THERE = '/project/build/surface-m7/turnipmetal'


def sources():
    """The two trees as they are here, in the container the Surface's kernel is built in, with a stamp of what they are: the pins,
    and every patch of patches/ and hardware/. kernel/collection.py asks for the stamp."""
    name, inside = container()
    inside('bash', '-c', f'rm -rf {THERE} && mkdir -p {THERE}/tm {THERE}/hw {THERE}/out')
    for source, to, paths in ((TREE, 'tm', ('kernel', 'gpu_abi.h')), (HWTREE, 'hw', ('adreno830', 'kits'))):
        files = ask('git', '-C', source, 'ls-files', '--cached', '--others', '--exclude-standard', *paths).splitlines()      # a patch may bring new ones
        packed = subprocess.run(['tar', '--no-xattrs', '-C', str(source), '-cf', '-', *files], check=True, capture_output=True,
                                env={**os.environ, 'COPYFILE_DISABLE': '1'}).stdout
        inside('tar', '--no-same-owner', '-C', f'{THERE}/{to}', '-xf', '-', input=packed)
    series = {str(p.relative_to(HERE)): hashlib.sha256(p.read_bytes()).hexdigest() for kind in ('patches', 'hardware') for p in patches(kind)}
    stamp = {'turnipmetal': PIN['kernel'], 'hardware': HARDWARE['commit'], 'patches': series}
    text = (json.dumps(stamp, indent=1, sort_keys=True) + '\n').encode()
    inside('tee', f'{THERE}/stamp.json', input=text, stdout=subprocess.DEVNULL)
    # The same stamp here: installer/desktop.py checks the collection's record against it (kernel/collection.py, inputs).
    (BASE / 'stamp.json').write_bytes(text)
    return name, inside


def kernel():
    """The core of kernel/, the hardware driver's rings and contexts and SurfaceTurnip.cpp as objects for the Surface's kernel
    (kernel_objects.py), compiled where the Surface's drivers are: in the container of kernel/prepare-linux.py, which gets the
    sources as they are here and gives the objects back to work/kernel. Nothing links or starts them."""
    name, inside = sources()
    out = WORK / 'kernel'
    for part in ('kernel_objects.py', 'SurfaceTurnip.cpp', 'SurfaceTurnip.h', 'Doze.h', 'RingChecks.h', 'X285Lists.h'):
        inside('bash', '-c', 'mkdir -p drivers/gpu/turnip && cat > "$1"', '--', f'drivers/gpu/turnip/{part}', input=(HERE / part).read_bytes())
    inside('python3', '-B', 'drivers/gpu/turnip/kernel_objects.py', f'{THERE}/tm', f'{THERE}/hw', f'{THERE}/out')
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    run('tar', '-C', out, '-xf', '-', input=subprocess.run(['docker', 'exec', name, 'tar', '-C', f'{THERE}/out', '-cf', '-', '.'],
                                                           check=True, capture_output=True).stdout)


# The list of X285Lists.h, for microcode.c.
MICROCODE_LIST = """#include "X285Lists.h"
extern "C" unsigned makeList(uint32_t *list,uint32_t *want,unsigned *wants)
{
    using namespace turnip;
    const unsigned ifpc=sizeof x285Ifpc/4,pwrup=sizeof x285Pwrup/4;
    unsigned n=4,w=0;
    uint32_t value=0x5a000000;
    const auto entry=[&](uint32_t pipe,uint32_t reg,bool back) {
        if(pipe)list[n++]=pipe<<12;
        list[n++]=reg;list[n++]=value;
        if(back) {want[w*3]=pipe;want[w*3+1]=reg;want[w*3+2]=value;++w;}
        ++value;
    };
    for(const uint32_t reg:x285Ifpc)entry(0,reg,false);
    for(const uint32_t reg:x285Pwrup)entry(0,reg,true);
    for(uint32_t pipe=FirstPipe;pipe<=LastPipe;++pipe)for(const PipeReg &r:x285Dynamic)if(r.pipes>>pipe&1)entry(pipe,r.reg,true);
    list[0]=list[1]=list[2]=0;list[3]=ifpc|pwrup<<8|x285Triplets<<16;
    *wants=w;
    return n;
}
"""


def microcode():
    mesa, out = Path(os.environ.get('MESA_SOURCE') or MESA), WORK / 'microcode'
    firmware = Path(os.environ.get('SURFACE_M7_FIRMWARE') or 'none').resolve() / 'gen80100_sqe.fw'
    freedreno, util = mesa / 'src/freedreno', mesa / 'src/util'
    if not firmware.is_file() or not (freedreno / 'qrisc').is_dir():
        sys.exit('this needs $SURFACE_M7_FIRMWARE with gen80100_sqe.fw, and the Mesa of "backend" or in $MESA_SOURCE')
    shutil.rmtree(out, ignore_errors=True)
    (out / 'obj').mkdir(parents=True)
    run(VENV / 'python3', '-B', mesa / 'src/compiler/isaspec/decode.py', '--xml', freedreno / 'qrisc/qrisc.xml', '--out-c', out / 'qrisc-isa.c', '--out-h', out / 'qrisc-isa.h')
    (out / 'adreno_pm4.xml.h').write_text(ask(VENV / 'python3', '-B', freedreno / 'registers/gen_header.py', '--rnn', freedreno / 'registers', '--no-validate',
                                              '--xml', freedreno / 'registers/adreno/adreno_pm4.xml', 'c-defines'))
    (out / 'paths.h').write_text('#define RNN_DEF_PATH "%s"\n#define RNN_PATH RNN_DEF_PATH\n' % (freedreno / 'registers'))
    (out / 'list.cpp').write_text(MICROCODE_LIST)
    names = [*(freedreno / 'qrisc' / f'{n}.c' for n in ('disasm', 'emu', 'emu-ds', 'emu-regs', 'emu-ui', 'util')), out / 'qrisc-isa.c',
             mesa / 'src/compiler/isaspec/isaspec.c', *(freedreno / 'rnn' / f'{n}.c' for n in ('rnn', 'rnndec', 'colors', 'path')),
             *(util / f'{n}.c' for n in ('ralloc', 'hash_table', 'set', 'os_file', 'u_printf', 'strtod', 'blob', 'string_buffer', 'u_debug', 'log', 'os_misc',
                                         'u_math', 'simple_mtx', 'u_call_once', 'os_time', 'half_float', 'double', 'softfloat', 'u_process', 'u_cpu_detect',
                                         'u_thread')),
             mesa / 'src/c11/impl/threads_posix.c', mesa / 'src/c11/impl/time.c', HERE / 'microcode.c', out / 'list.cpp']
    has = [f'-DHAVE___BUILTIN_{n}' for n in ('FFS', 'FFSLL', 'CLZ', 'CLZLL', 'CTZ', 'POPCOUNT', 'POPCOUNTLL', 'EXPECT', 'UNREACHABLE')]
    flags = ['-O1', '-w', '-include', out / 'paths.h', '-DHAVE_STRUCT_TIMESPEC', '-DHAVE_PTHREAD', '-DUTIL_ARCH_LITTLE_ENDIAN=1', '-DUTIL_ARCH_BIG_ENDIAN=0', *has,
             *(flag for folder in (HERE, out, mesa / 'include', mesa / 'src', util, freedreno, freedreno / 'common', freedreno / 'rnn', freedreno / 'qrisc',
                                   mesa / 'src/compiler/isaspec', Path(ask('xcrun', '--show-sdk-path')) / 'usr/include/libxml2') for flag in ('-I', folder))]

    def compiled(source):
        made = out / 'obj' / f'{source.parent.name}-{source.stem}.o'
        run(*(('clang++', '-std=c++20') if source.suffix == '.cpp' else ('clang', '-std=gnu11')), *flags, '-c', source, '-o', made)
        return made
    with concurrent.futures.ThreadPoolExecutor(int(JOBS)) as pool:
        made = dict(zip(names, pool.map(compiled, names)))
    tool, own = made.pop(names[0]), [made.pop(n) for n in names[-2:]]
    run('clang', tool, *made.values(), '-lxml2', '-lz', '-o', out / 'listing')
    run('clang', *own, *made.values(), '-lxml2', '-lz', '-lc++', '-o', out / 'microcode')
    listing = ask(out / 'listing', '-u', firmware)
    (out / 'gen80100_sqe.asm').write_text(listing)
    end = re.search(r'CP_ME_INIT:\n(?:\w+:\n)*(?:.*\n){0,4}?brne \$\w+, b0, #l(\d+)', listing)
    routine = re.search(r'\nfxn(\d+):\ncread \$\w+, \[\$00 \+ 0x401\]', listing)
    if not end or not routine:
        sys.exit('this program is another one: its CP_ME_INIT or its routine for the list is not where it was')
    run(out / 'microcode', firmware, end[1], routine[1])


STEPS = {'tree': tree, 'backend': backend, 'llvm': llvm, 'compiler': compiler, 'driver': driver}

if __name__ == '__main__':
    wanted = sys.argv[1:]
    if not wanted or (wanted[0] != 'test' and set(wanted) - {'all', 'kernel', 'rings', 'sources', 'programs', 'microcode', *STEPS}):
        sys.exit(__doc__)
    environment()
    if wanted[0] == 'test':
        sys.exit(test(wanted[1:]))
    if {'kernel', 'rings', 'sources'} & set(wanted):
        patched()
        hardware()
    for step in [s for w in wanted for s in (STEPS if w == 'all' else (w,))]:
        print(f'== {step}', flush=True)
        if step == 'rings' and any([rings(page) for page in (4096, 16384)]):
            sys.exit(1)
        if step != 'rings':
            ({'kernel': kernel, 'sources': sources, 'programs': programs, 'microcode': microcode}.get(step) or STEPS[step])()
