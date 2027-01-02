// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// One writer on the SAM worker only. Numeric summaries go to a new bounded
// Data file. No open vnodes survive a poll or hold up disk unmount.
#pragma once
#include "../platform/DataVolume.h"
#include "../platform/Version.h"
#include "Thin.h"

namespace sam {
static_assert(sizeof(SURFACE_VERSION) <= 18);     // PATH below has room for that
struct Journal {
    static constexpr unsigned limit = 512*1024;
    char small[2048]{};
    char path[80]{};    // the longest name has 61 and the version; the SAM's journal is on its worker's stack
    uint64_t fileID = 0;
    unsigned used = 0, offset = 0;
    // rc28. Memory for what is written before the Data volume is there; without
    // it, or when it is full, the lines that do not fit any more are counted.
    char *early = nullptr;
    unsigned room = 0, dropped = 0;
    // 27.3-1.1.10. Instead of the small one, for lines that wait for a beat (Beat.h). WAITS: whoever calls flush() is content to have his lines written later, by
    // write(), which their owner calls, or when there is no room left.
    char *wide = nullptr;
    unsigned wideRoom = 0;
    bool waits = false;
    // How much of WIDE is not in the file yet, for whoever reads it when the kernel has stopped: never more than is there, and nothing of it is overwritten before this is 0.
    unsigned *told = nullptr;
    unsigned moves = 0;             // how often the text has begun anew
    void tell()
    {
        if (!told) return;
        __atomic_store_n(told, early || !wide ? 0 : used, __ATOMIC_RELEASE);
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
    }
    // rc29. What the records cost, in microseconds if CLOCK is set: SAID the
    // system's log and with it the text console, WRITTEN the volume.
    unsigned (*clock)() = nullptr;
    unsigned said = 0, written = 0;
    // rc30. Lines go to the file alone. Until rc29 IOLog had each of them too: on
    // the Surface that took 9.5 s of the GPU's start and 17 s of the SAM's
    // worker, since XNU has the calling thread draw the text console (rc29).
    // LOUD, the boot argument surface-echo=1, brings that back.
    bool loud = false;
    // 27.3-0.0.17. HARD: every flush also has the volume bring its own records and the drive's cache to the disk, as fcntl's
    // F_FULLFSYNC does. Without it a file that is seconds old is not there after a reset: 27.3-0.0.16 lost the journal of the
    // start it was made for. HARDERROR is the last answer; the lines count as written all the same.
    bool hard = false;
    int hardError = 0;
    int previousError = 0;
    // 27.3-1.1.3. For a start that lasts for weeks. The first file ends at LIMIT as before and stays as it is. With ROLLS two others follow it in turn, each as long, so that the last
    // part is always there: surface-later-...-a.log and -b.log, with the version and the number of the first. Not "devices", for by that name the tools find the start's first file.
    // TURN: how often that has happened.
    // 27.3-1.1.5. At the pace of the first file each of the two lasted seventeen minutes, and the last seventeen to thirty-five were there. THIN (Thin.h) writes much less from then on: a file
    // lasts for some hours at rest, and as long a time before the newest line is there at the least.
    bool rolls = false;
    unsigned turn = 0;
    Thin *thin = nullptr;
#ifdef SURFACE_M7
    bool gpuTrial = false;
    unsigned slot = 0;
#endif

    char *text() { return early ? early : wide ? wide : small; }
    unsigned capacity() const { return early ? room : wide ? wideRoom : unsigned(sizeof(small)); }
    // While nothing is in it: before the first line, or behind HOLD.
    bool widen(unsigned bytes)
    {
        if (wide || (used && !early) || offset) return false;
        wide = static_cast<char *>(IOMallocData(bytes));
        wideRoom = wide ? bytes : 0;
        return wide != nullptr;
    }
    // Before the first line.
    bool hold(unsigned bytes)
    {
        if (early || used || offset) return false;
        early = static_cast<char *>(IOMallocData(bytes));
        room = early ? bytes : 0;
        return early != nullptr;
    }
    // What has been written so far is on the volume or, in the early boot,
    // whole in memory.
    bool kept() const { return early ? !dropped : !previousError && fileID && !used; }
    // Its text is on the volume: go on with the small buffer.
    void settle()
    {
        if (!early || used || !offset) return;
        IOFreeData(early, room);
        early = nullptr;
        room = 0;
    }

    // The end, also without a volume: what is left in memory is lost.
    void leave()
    {
        if (early) IOFreeData(early, room);
        if (wide) IOFreeData(wide, wideRoom);
        early = wide = nullptr;
        room = wideRoom = used = 0;
    }

    // rc31. Whole lines that other drivers have formatted, at most what the small
    // buffer holds. LINES has room for one more character behind N.
    __attribute__((noinline)) void add(char *lines, unsigned n)
    {
        if (loud) for (unsigned at = 0, end; at < n; at = end) {
            for (end = at; end < n && lines[end++] != '\n';) {}
            const char next = lines[end];
            lines[end] = 0;
            const unsigned begin = clock ? clock() : 0;
            IOLog("%s", lines + at);
            if (clock) said += clock() - begin;
            lines[end] = next;
        }
        if (thin && turn) {
            unsigned to = 0;
            for (unsigned at = 0, end; at < n; at = end) {
                for (end = at; end < n && lines[end++] != '\n';) {}
                if (!thin->pass(lines + at, end - at, turn)) continue;
                if (to != at) memmove(lines + to, lines + at, end - at);
                to += end - at;
            }
            n = to;
        }
        if (!n || offset >= limit) return;
        if (used + n > capacity()) write();
        if (used + n > capacity()) { ++dropped; return; }
        memcpy(text() + used, lines, n);
        used += n;
        tell();
    }

    // For the screen alone, where a boot that ends before there is a volume
    // leaves nothing else. Short, and without a new line if it comes often.
    __attribute__((noinline, format(printf, 2, 3))) void show(const char *format, ...)
    {
        char buf[96];
        va_list ap;
        va_start(ap, format);
        const int n = vsnprintf(buf, sizeof(buf), format, ap);
        va_end(ap);
        if (n <= 0) return;
        const unsigned begin = clock ? clock() : 0;
        IOLog("%s", buf);
        if (clock) said += clock() - begin;
    }

    // A kernel thread has 16 KB of stack and a synchronous write to the Data
    // volume needs most of it. So the text is formatted in a frame that has
    // returned before flush(), and callers keep large objects off the stack.
    void line(const char *format, ...) __attribute__((format(printf, 2, 3)))
    {
        va_list ap;
        va_start(ap, format);
        const bool full = !put(false, format, ap);
        va_end(ap);
        if (!full) return;
        write();
        va_start(ap, format);
        put(true, format, ap);
        va_end(ap);
    }
    // False if the line is valid and needs a flush first.
    __attribute__((noinline)) bool put(bool again, const char *format, va_list ap)
    {
        char buf[768]; // Full-width stop registers and WindowServer counters.
        int n = vsnprintf(buf, sizeof(buf), format, ap);
        if (n <= 0 || unsigned(n) >= sizeof(buf)) return true;
        if (loud && !again) {
            const unsigned begin = clock ? clock() : 0;
            IOLog("%s", buf);
            if (clock) said += clock() - begin;
        }
        if (offset >= limit || (thin && !again && !thin->pass(buf, unsigned(n), turn))) return true;
        if (used + n > capacity()) { dropped += again; return again; }
        memcpy(text() + used, buf, n);
        used += n;
        tell();
        return true;
    }
    // Apart from the write: vnode_attr is several hundred bytes.
    __attribute__((noinline)) int identify(vnode_t vp, bool pair, uint64_t prior, vfs_context_t ctx)
    {
        struct vnode_attr a;
        VATTR_INIT(&a);
        VATTR_WANTED(&a, va_fileid);
        VATTR_WANTED(&a, va_data_size);
        VATTR_WANTED(&a, va_nlink);
        int err = vnode_getattr(vp, &a, ctx);
        if (!err && (!VATTR_IS_SUPPORTED(&a, va_fileid) || !VATTR_IS_SUPPORTED(&a, va_nlink) ||
                     !VATTR_IS_SUPPORTED(&a, va_data_size) || !a.va_fileid || a.va_nlink != 1 ||
                     a.va_data_size != (pair ? 0 : offset) || (prior && prior != a.va_fileid))) err = EINVAL;
        if (!err && !pair) fileID = a.va_fileid;
        return err;
    }

    // The two later files: cut back to what is known to be in it. For one that is begun that is nothing, and the kernel's vnode_open() does not empty a file, whatever it is told
    // (vn_open_auth hands O_TRUNC back, and only the system call acts on it). In the middle it takes away what a failed write has left behind. Nothing that has another name.
    __attribute__((noinline)) int cut(vnode_t vp, vfs_context_t ctx)
    {
        struct vnode_attr a;
        VATTR_INIT(&a);
        VATTR_WANTED(&a, va_nlink);
        VATTR_WANTED(&a, va_data_size);
        int err = vnode_getattr(vp, &a, ctx);
        if (!err && (!VATTR_IS_SUPPORTED(&a, va_nlink) || !VATTR_IS_SUPPORTED(&a, va_data_size) || a.va_nlink != 1)) err = EINVAL;
        if (err || a.va_data_size <= offset) return err;
        VATTR_INIT(&a);
        VATTR_SET(&a, va_data_size, offset);
        return vnode_setattr(vp, &a, ctx);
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
        constexpr const char *mount = surface6::DataVolume::path;
        int err = surface6::DataVolume::open(dir, true, ctx);
        if (err) return err;
        auto mp = vnode_mount(dir);
        const bool later = turn && !pair;       // one of the two later files, which may be there from before
        const int flags = FWRITE | (prior ? 0 : later ? O_CREAT : O_CREAT | O_EXCL);
        if (later && !prior) {
            err = vnode_open(path, flags, 0644, lookup, &vp, ctx);
        } else if (!prior) {
#ifdef SURFACE_M7
            if (gpuTrial && !pair) {
                // One bounded journal per hardware lease. Never truncate an
                // earlier session, including an interrupted recovery.
                err=EEXIST;
                for (;slot<2048 && err==EEXIST;slot++) {
                    if (!slot) snprintf(name,sizeof(path),"%s/private/var/log/surface-gpu-" SURFACE_VERSION ".log",mount);
                    else snprintf(name,sizeof(path),"%s/private/var/log/surface-gpu-" SURFACE_VERSION "-%04u.log",mount,slot);
                    // rc12: readable by the user, so that a field read needs no
                    // administrator. Counts, register values and addresses inside
                    // the GPU's own window; no names, hashes or program data.
                    err=vnode_open(name,flags,0644,lookup,&vp,ctx);
                }
            } else
#endif
            // The version is in the name, and each boot of it has a file: the first
            // without a number. Until rc32 surface-m61-NNNN.log and surface-m66-NNNN.bin.
            for (unsigned i = 0; i < 2048; ++i) {
                const char *kind = pair ? "radio" : "devices", *end = pair ? "bin" : "log";
                if (!i) snprintf(name, pair ? sizeof(local) : sizeof(path), "%s/private/var/log/surface-%s-" SURFACE_VERSION ".%s", mount, kind, end);
                else snprintf(name, pair ? sizeof(local) : sizeof(path), "%s/private/var/log/surface-%s-" SURFACE_VERSION "-%04u.%s", mount, kind, i, end);
                err = vnode_open(name, flags, pair ? 0600 : 0644, lookup, &vp, ctx);
                if (err != EEXIST) break;
            }
        } else {
            err = vnode_open(path, flags, 0, lookup, &vp, ctx);
        }
        if (!err) {
            if (vnode_mount(vp) != mp || !vnode_isreg(vp)) err = EINVAL;
            if (!err && later) err = cut(vp, ctx);
            if (!err) err = identify(vp, pair != nullptr, prior, ctx);
            if (!err) {
                int resid = 0;
                err = vn_rdwr(UIO_WRITE, vp, pair ? (char *)pair : text(), int(length), pair ? 0 : offset, UIO_SYSSPACE,
                              IO_APPEND | IO_SYNC, vfs_context_ucred(ctx), &resid, vfs_context_proc(ctx));
                if (!err && resid) err = EIO;
                if (!err) {
                    if (!pair) { offset += used; used = 0; ++moves; tell(); }
                    err = VNOP_FSYNC(vp, MNT_WAIT, ctx);
                    if (!err && hard) hardError = VNOP_IOCTL(vp, F_FULLFSYNC, nullptr, 0, ctx);
                }
            }
            const int closed = vnode_close(vp, flags, ctx);
            if (!err) err = closed;
        }
        vnode_put(dir);
        return err;
    }

    // The file is full: the one after it. Nothing is written here; the next append() makes it, or empties it.
    __attribute__((noinline)) bool next()
    {
        // The graphics driver's since 27.3-1.1.19. Its later files have a name of their own, for the same reason.
#ifdef SURFACE_M7
        const char *const first = gpuTrial ? "/surface-gpu-" : "/surface-devices-", *const later = gpuTrial ? "/surface-gpuon-" : "/surface-later-";
#else
        const char *const first = "/surface-devices-", *const later = "/surface-later-";
#endif
        const unsigned a = unsigned(strlen(first)), b = unsigned(strlen(later));
        unsigned n = 0, at = 0;
        while (n < sizeof(path) && path[n]) ++n;
        if (!fileID || n < 8 || n >= sizeof(path)) return false;
        if (!turn) {
            while (at + a < n && memcmp(path + at, first, a)) ++at;
            if (at + a >= n || memcmp(path + n - 4, ".log", 4) || n + b + 3 > sizeof(path) + a) return false;
            memmove(path + at + b, path + at + a, n - 4 - at - a);      // first: the new name may be the longer one
            memcpy(path + at, later, b);
            n = n + b - a;                                      // "devices" has two letters more and -a has two; "gpuon" two more than "gpu", and PATH has room for that
            memcpy(path + n - 4, "-a.log", 7);
        } else path[n - 5] = path[n - 5] == 'a' ? 'b' : 'a';
        ++turn;
        fileID = 0;
        offset = 0;
        return true;
    }

    void flush() { if (!waits) write(); }
    void write()
    {
        if (!used || offset >= limit) return;
        // With ROLLS a file is never exactly full: put() and add() take nothing more at LIMIT, and nobody would come here again to begin the next one.
        if (offset + used + rolls > limit && !(rolls && next())) { offset = limit; return; }
        const unsigned begin = clock ? clock() : 0;
        int error = append();
        if (clock) written += clock() - begin;
        if (error != previousError)
            IOLog("Surface M61 journal error=%d bytes=%u\n", error, offset);
        previousError = error;
        settle();
    }
};
} // namespace sam
