// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The version, in this one place: the kernel, the loader, the plug-ins and the
// test programs include it, and the scripts read it with version.py. A new
// version changes the three lines below, and gets an entry in
// docs/<lang>/changelog.md.
//   SURFACE_VERSION     the macOS it is for, then our port
//   SURFACE_VERSION_ID  the same as a part of a name in code
//   SURFACE_REVISION    of the GPU's journal, one more each time; the loader
//                       and the kernel recognize each other by it (GpuBoot.h)
// Not one of the three: SURFACE_DRIVER_ID is the version in which the files of
// the Metal driver (TurnipMetal.bundle) last changed. Its folder on the system
// volume has it in its name, and the kernel asks for that folder. It gets the
// new version's id only together with new sums in drivers/gpu/turnip/driver.sums.
#pragma once
#define SURFACE_VERSION "27.3-0.10.39"
#define SURFACE_VERSION_ID "27_3_0_10_39"
#define SURFACE_REVISION 234
#define SURFACE_DRIVER_ID "27_3_0_0_20"
