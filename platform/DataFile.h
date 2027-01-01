// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.1.9. A file of the machine's owner that a driver reads: firmware and settings from Microsoft's driver package, which the installer has
// put into one folder of the Data volume. Only a plain file there that belongs to root and that nobody else can write.
#pragma once
#include <IOKit/IOLib.h>
#include "DataVolume.h"

namespace surface6 {
struct DataFile {
    static constexpr const char *folder = "/private/var/db/surface-2076";
    vnode_t file = nullptr;
    uint64_t bytes = 0;
    __attribute__((noinline)) int open(const char *name)
    {
        char path[128];
        const int n = snprintf(path, sizeof(path), "%s%s/%s", DataVolume::path, folder, name);
        if (file || n <= 0 || unsigned(n) >= sizeof(path)) return EINVAL;
        vfs_context_t ctx = vfs_context_kernel();
        vnode_t dir = nullptr;
        int err = DataVolume::open(dir, false, ctx);
        if (err) return err;
        if (!(err = vnode_open(path, FREAD, 0, VNODE_LOOKUP_NOFOLLOW_ANY, &file, ctx))) {
            vnode_attr a;
            VATTR_INIT(&a);
            VATTR_WANTED(&a, va_uid);
            VATTR_WANTED(&a, va_mode);
            VATTR_WANTED(&a, va_data_size);
            err = vnode_getattr(file, &a, ctx);
            if (!err && (vnode_mount(file) != vnode_mount(dir) || !vnode_isreg(file) || a.va_uid || (a.va_mode & 022))) err = EPERM;
            if (err) close(); else bytes = a.va_data_size;
        } else file = nullptr;
        vnode_put(dir);
        return err;
    }
    int read(uint64_t at, void *to, size_t n) const
    {
        vfs_context_t ctx = vfs_context_kernel();
        int left = 0;
        if (!file || at > bytes || n > bytes - at || n > 1u << 24) return EINVAL;
        const int err = vn_rdwr(UIO_READ, file, static_cast<caddr_t>(to), int(n), off_t(at), UIO_SYSSPACE, 0, vfs_context_ucred(ctx), &left, vfs_context_proc(ctx));
        return err ? err : left ? EIO : 0;
    }
    void close() { if (file) (void)vnode_close(file, FREAD, vfs_context_kernel()); file = nullptr; }
    // The whole of a small one, with a zero behind it. The caller gives it back with IOFree(DATA, BYTES + 1).
    static uint8_t *whole(const char *name, uint32_t most, uint32_t &bytes)
    {
        DataFile f;
        if (f.open(name)) return nullptr;
        uint8_t *data = f.bytes && f.bytes <= most ? static_cast<uint8_t *>(IOMalloc(f.bytes + 1)) : nullptr;
        bytes = uint32_t(f.bytes);
        if (data && f.read(0, data, bytes)) { IOFree(data, bytes + 1); data = nullptr; }
        if (data) data[bytes] = 0;
        f.close();
        return data;
    }
};
} // namespace surface6
