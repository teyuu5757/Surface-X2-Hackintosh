// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// How often the neural engine's service asks for a picture that it may not have (drivers/npu/user/patches/0010). The system's IOSurfaceLookup() and the kernel's door are played here.
#undef NDEBUG
#import <IOSurface/IOSurface.h>
#include <cassert>
#include <set>
static unsigned asked, doors; static std::set<uint32_t> ours, door;
static IOSurfaceRef look(uint32_t sid) { ++asked; return ours.count(sid) ? reinterpret_cast<IOSurfaceRef>(uintptr_t(sid) << 4) : nullptr; }
#define IOSurfaceLookup look
#include "ane_bridge/X1EAneCore.hpp"

static int rw(uint32_t sid, bool write, uint64_t off, uint64_t len, void *data, uint64_t *cap)
{
    ++doors; assert(!write && !off && !len && !data && cap);
    if (!door.count(sid)) return -1;
    *cap = 4096; return 0;
}
static bool has(uint32_t sid) { return x1e_ane::surface_of(sid) != nullptr; }

int main()
{
    // Without the door nothing is different, and nothing is remembered.
    for (int i = 0; i < 5; ++i) assert(!has(7)); assert(asked == 5 && !doors && !has(0) && asked == 5);
    x1e_ane::g_picture_rw = rw; door = {7, 8, 9}; ours = {20};
    // Another program's: asked once, then only the door. One that we may have: found every time, and the door is not troubled.
    asked = 0; for (int i = 0; i < 100; ++i) assert(!has(7) && !has(8)); assert(asked == 2 && doors == 198);
    doors = 0; for (int i = 0; i < 100; ++i) assert(has(20)); assert(asked == 102 && !doors);
    // The number now belongs to one that we may have, and the door no longer has it: found, and forgotten that it was refused.
    door.erase(7); ours.insert(7); asked = doors = 0; assert(has(7) && asked == 1 && doors == 1 && has(7) && asked == 2 && doors == 1);
    // Neither has it: asked each time, as before. Nothing grows for ever.
    asked = 0; for (int i = 0; i < 3; ++i) assert(!has(30)); assert(asked == 3);
    asked = 0; for (uint32_t i = 0; i < 20000; ++i) { door.insert(1000 + i); assert(!has(1000 + i) && !has(1000 + i)); } assert(asked == 20000);
    puts("PASS pictures of other programs: asked for once, then the door");
}
