// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.0.2. One word of eight characters in a file on the Data volume, that a
// driver leaves for the next start. Written through to the disk before it goes on:
// since 27.3-0.1.1 with what the drive itself holds back (Journal.h, HARD), for a
// word is there to outlive a reset that may come at once.
#pragma once
#include "DataVolume.h"

namespace surface6 {
struct DataNote {
    static constexpr unsigned size = 8;
    // 0, ENOENT if there is none yet, or another error.
    __attribute__((noinline)) static int move(const char *name, char (&word)[size + 1], bool write)
    {
        char path[96];
        const int n = snprintf(path, sizeof(path), "%s/private/var/log/%s", DataVolume::path, name);
        if (n <= 0 || unsigned(n) >= sizeof(path)) return EINVAL;
        vfs_context_t ctx = vfs_context_kernel();
        vnode_t dir = nullptr, vp = nullptr;
        int err = DataVolume::open(dir, write, ctx);
        if (err) return err;
        const int flags = write ? FWRITE | O_CREAT : FREAD;
        err = vnode_open(path, flags, 0644, VNODE_LOOKUP_NOFOLLOW_ANY, &vp, ctx);
        if (!err) {
            if (vnode_mount(vp) != vnode_mount(dir) || !vnode_isreg(vp)) err = EINVAL;
            int left = 0;
            if (!err) err = vn_rdwr(write ? UIO_WRITE : UIO_READ, vp, word, int(size), 0, UIO_SYSSPACE,
                                    write ? IO_SYNC : 0, vfs_context_ucred(ctx), &left, vfs_context_proc(ctx));
            if (!err && left) err = EIO;
            if (!err && write) err = VNOP_FSYNC(vp, MNT_WAIT, ctx);
            if (!err && write) (void)VNOP_IOCTL(vp, F_FULLFSYNC, nullptr, 0, ctx);
            const int closed = vnode_close(vp, flags, ctx);
            if (!err) err = closed;
        }
        vnode_put(dir);
        word[size] = 0;
        return err;
    }
    static int read(const char *name, char (&word)[size + 1]) { return move(name, word, false); }
    static int write(const char *name, const char *text)
    {
        char word[size + 1];
        for (unsigned i = 0; i < size; ++i) word[i] = *text ? *text++ : ' ';
        return move(name, word, true);
    }
};
} // namespace surface6
