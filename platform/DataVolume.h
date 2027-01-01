// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The Data volume of the running system, at its place. Before it is mounted the
// lookup finds nothing or another mount, which is no error to the caller.
#pragma once
extern "C" {
#include <sys/fcntl.h>
#include <sys/mount.h>
#include <sys/vnode.h>
#include <sys/errno.h>
}

namespace surface6 {
struct DataVolume {
    static constexpr const char *path = "/System/Volumes/Data";
    // On success the caller owns DIR and ends with vnode_put().
    static int open(vnode_t &dir, bool writable, vfs_context_t ctx)
    {
        dir = nullptr;
        int err = vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW_ANY, &dir, ctx);
        if (err) return err;
        auto mp = vnode_mount(dir);
        if (!mp || !vnode_isvroot(dir) || (writable && vfs_isrdonly(mp)) ||
            strcmp(vfs_statfs(mp)->f_mntonname, path)) {
            vnode_put(dir);
            dir = nullptr;
            return EROFS;
        }
        return 0;
    }
    static bool mounted(bool writable = false)
    {
        vnode_t dir;
        if (open(dir, writable, vfs_context_kernel())) return false;
        vnode_put(dir);
        return true;
    }
};
} // namespace surface6
