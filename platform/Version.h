// SPDX-License-Identifier: MIT
// The version, in this one place: the kernel, the loader, the plug-ins and the
// test programs include it, and the scripts read it with version.py. A new
// version changes the three lines below, and gets an entry in
// docs/<lang>/changelog.md.
//   SURFACE_VERSION     the macOS it is for, then our port
//   SURFACE_VERSION_ID  the same as a part of a name in code
//   SURFACE_REVISION    of the GPU's journal, one more each time; the loader
//                       and the kernel recognize each other by it (GpuBoot.h)
#pragma once
#define SURFACE_VERSION "27.3-0.0.15"
#define SURFACE_VERSION_ID "27_3_0_0_15"
#define SURFACE_REVISION 77
