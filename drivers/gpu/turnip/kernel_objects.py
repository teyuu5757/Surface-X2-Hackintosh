#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
"""The core of TurnipMetal's kernel/, and the rings and contexts of its hardware driver, as objects for the Surface's kernel.

Run where the Surface's drivers are compiled (the Linux container of kernel/prepare-linux.py), from the root of the project:

    python3 -B drivers/gpu/turnip/kernel_objects.py <TurnipMetal's sources> <the hardware driver's GPU folder> <folder for the objects>

Each file is compiled with the command that the kernel's own build used for one of its files, as kernel/collection.py does for the
Surface's drivers, plus the folders of the sources. With them SurfaceTurnip.cpp, which starts the whole on the Surface. Nothing is
linked here: the list of what the objects ask of the kernel is written beside them (undefined.txt). build.py's "kernel" brings the
sources here and the objects back; kernel/collection.py calls compile() for the display's extension, of which they become a part.
"""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'kernel'))
import collection  # noqa: E402

C = ('ArmSmmu4K/ArmSmmu4KContext.c', 'ArmSmmu4K/ArmSmmu4KPaged.c', 'ArmSmmu4K/ArmSmmu4KProgram.c')
CXX = ('GpuCache.cpp', 'GpuDevice.cpp', 'GpuMemory.cpp', 'GpuPrice.cpp', 'GpuResidency.cpp', 'GpuScheduler.cpp', 'GpuSpace.cpp', 'GpuSurfaceCache.cpp',
       'GpuUserClient.cpp', 'GpuWindows.cpp')
# Of the hardware driver: what hardware/series is about. Its power, firmware and start are the tablet's.
DRIVER_C = ('kits/AdrenoPM4/AdrenoPM4.c',)
DRIVER_CXX = ('adreno830/A830Rings.cpp', 'adreno830/NativeAdrenoRing.cpp', 'adreno830/NativeAdrenoSmmuContext.cpp',
              'adreno830/NativeAdrenoGmuContext.cpp', 'adreno830/NativeAdrenoGpuContext.cpp', 'adreno830/NativeAdrenoPwrup.cpp')
# The Surface's own: the start of all this behind its power-up (SurfaceTurnip.h).
OWN_CXX = ('SurfaceTurnip.cpp',)
# Where build.py puts the two trees in the container, from the root of the project.
TREES = ('build/surface-m7/turnipmetal/tm', 'build/surface-m7/turnipmetal/hw')

# What the kernel's own headers need under -Wall in C++, as for the Surface's drivers (kernel/collection.py, compile_object).
QUIET = ['-Wno-unused-parameter', '-Wno-deprecated-declarations', '-Wno-missing-designated-field-initializers', '-Wno-c99-designator',
         '-Wno-reorder-init-list', '-Wno-deprecated-enum-enum-conversion', '-Wno-deprecated-volatile']


def symbols(*args):
    return subprocess.run(['llvm-nm', *args], check=True, capture_output=True, text=True).stdout.splitlines()


def compile(tree, driver, out):
    """The objects, in the order they were compiled."""
    base = collection.DESKTOP_KERNEL.parent / 'kernel-el2/obj/DEVELOPMENT_ARM64_BCM2837'
    core, own = tree / 'kernel', Path(__file__).resolve().parent
    out.mkdir(parents=True, exist_ok=True)
    folders = (core, core / 'ArmSmmu4K', tree, driver / 'adreno830', driver / 'kits/AdrenoPM4', own)
    includes = [flag for folder in folders for flag in ('-I', str(folder))]
    objects = []
    c, cxx = base / 'bsd/DEVELOPMENT/tty.o.json', base / 'iokit/DEVELOPMENT/IOPlatformExpert.cpo.json'
    for sources, folder, recipe, more in ((C, core, c, []), (CXX, core, cxx, QUIET), (DRIVER_C, driver, c, []), (DRIVER_CXX, driver, cxx, QUIET),
                                          (OWN_CXX, own, cxx, QUIET)):
        for name in sources:
            record, command = collection.object_recipe(recipe, folder / name)
            objects.append(out / (Path(name).stem + '.o'))
            subprocess.run([*command, *includes, '-Wall', '-Werror', *more, '-o', str(objects[-1])], cwd=record['directory'], check=True)
    return objects


def main(tree, driver, out):
    objects = compile(tree, driver, out)
    defined = {line.split()[-1] for o in objects for line in symbols('--defined-only', str(o)) if len(line.split()) == 3}
    undefined = {line.split()[-1] for o in objects for line in symbols('--undefined-only', str(o)) if line.strip()}
    (out / 'undefined.txt').write_text(''.join(name + '\n' for name in sorted(undefined - defined)))
    print(f'{len(objects)} objects, {sum(o.stat().st_size for o in objects)} bytes, {len(undefined - defined)} names asked of the kernel')


if __name__ == '__main__':
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    main(*(Path(argument).resolve() for argument in sys.argv[1:]))
