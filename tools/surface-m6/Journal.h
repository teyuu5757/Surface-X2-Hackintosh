// SPDX-License-Identifier: MIT
// One writer on the SAM worker only. Numeric summaries go to IOLog and a new
// bounded Data file. No open vnodes survive a poll or hold up disk unmount.
#pragma once
extern "C" {
#include <sys/fcntl.h>
#include <sys/mount.h>
#include <sys/vnode.h>
#include <sys/errno.h>
}

namespace sam {
struct Journal {
    static constexpr unsigned limit = 512*1024;
    char data[2048]{};
    char path[96]{};
    uint64_t fileID = 0;
    unsigned used = 0, offset = 0;
    int previousError = 0;
#ifdef SURFACE_M7
    bool gpuTrial = false;
    unsigned slot = 0;
#endif

    void line(const char *format, ...) __attribute__((format(printf, 2, 3)))
    {
        char buf[512]; // Room for the r8 raster record even with full-width fault words.
        va_list ap;
        va_start(ap, format);
        int n = vsnprintf(buf, sizeof(buf), format, ap);
        va_end(ap);
        if (n <= 0 || unsigned(n) >= sizeof(buf)) return;
        IOLog("%s", buf);
        if (offset >= limit) return;
        if (used + n > sizeof(data)) flush();
        if (used + n > sizeof(data)) return;
        memcpy(data + used, buf, n);
        used += n;
    }

    // A private binary pair uses the same Data mount and vnode checks, but
    // never appends to an existing file or emits its contents to IOLog.
    int append(const void *pair = nullptr, unsigned size = 0)
    {
        if (pair && size!=2048) return EINVAL;
        char local[96]{};
        char *name=pair ? local : path;
        const auto prior=pair ? 0 : fileID;
        const unsigned length=pair ? size : used;
        vfs_context_t ctx = vfs_context_kernel();
        vnode_t dir = nullptr, vp = nullptr;
        constexpr int lookup = VNODE_LOOKUP_NOFOLLOW_ANY;
        constexpr const char *mount = "/System/Volumes/Data";
        int err = vnode_lookup(mount, lookup, &dir, ctx);
        if (err) return err;
        auto mp = vnode_mount(dir);
        if (!mp || !vnode_isvroot(dir) || vfs_isrdonly(mp) ||
            strcmp(vfs_statfs(mp)->f_mntonname, mount)) {
            vnode_put(dir);
            return EROFS;
        }
        const int flags = FWRITE | (prior ? 0 : O_CREAT | O_EXCL);
        if (!prior) {
#ifdef SURFACE_M7
            if (gpuTrial && !pair) {
                // One bounded journal per hardware lease. Never truncate an
                // earlier session, including an interrupted recovery.
                err=EEXIST;
                for (;slot<2048 && err==EEXIST;slot++) {
                    if (!slot) snprintf(name,sizeof(path),"%s/private/var/log/surface-m7-r20.log",mount);
                    else snprintf(name,sizeof(path),"%s/private/var/log/surface-m7-r20-%04u.log",mount,slot);
                    err=vnode_open(name,flags,0600,lookup,&vp,ctx);
                }
            } else
#endif
            for (unsigned i = 0; i < 64; ++i) {
                if (pair) snprintf(name, sizeof(local), "%s/private/var/log/surface-m66-%02u.bin", mount, i);
                else snprintf(name, sizeof(path), "%s/private/var/log/surface-m61-%02u.log", mount, i);
                err = vnode_open(name, flags, pair ? 0600 : 0644, lookup, &vp, ctx);
                if (err != EEXIST) break;
            }
        } else {
            err = vnode_open(path, flags, 0, lookup, &vp, ctx);
        }
        if (!err) {
            if (vnode_mount(vp) != mp || !vnode_isreg(vp)) err = EINVAL;
            struct vnode_attr a;
            VATTR_INIT(&a);
            VATTR_WANTED(&a, va_fileid);
            VATTR_WANTED(&a, va_data_size);
            VATTR_WANTED(&a, va_nlink);
            if (!err) err = vnode_getattr(vp, &a, ctx);
            if (!err && (!VATTR_IS_SUPPORTED(&a, va_fileid) || !VATTR_IS_SUPPORTED(&a, va_nlink) ||
                         !VATTR_IS_SUPPORTED(&a, va_data_size) || !a.va_fileid || a.va_nlink != 1 ||
                         a.va_data_size != (pair ? 0 : offset) || (prior && prior != a.va_fileid))) err = EINVAL;
            if (!err) {
                if (!pair) fileID = a.va_fileid;
                int resid = 0;
                err = vn_rdwr(UIO_WRITE, vp, pair ? (char *)pair : data, int(length), pair ? 0 : offset, UIO_SYSSPACE,
                              IO_APPEND | IO_SYNC, vfs_context_ucred(ctx), &resid, vfs_context_proc(ctx));
                if (!err && resid) err = EIO;
                if (!err) {
                    if (!pair) { offset += used; used = 0; }
                    err = VNOP_FSYNC(vp, MNT_WAIT, ctx);
                }
            }
            const int closed = vnode_close(vp, flags, ctx);
            if (!err) err = closed;
        }
        vnode_put(dir);
        return err;
    }

    void flush()
    {
        if (!used || offset >= limit) return;
        if (offset + used > limit) { offset = limit; return; }
        int error = append();
        if (error != previousError)
            IOLog("Surface M61 journal error=%d bytes=%u\n", error, offset);
        previousError = error;
    }
};
} // namespace sam
