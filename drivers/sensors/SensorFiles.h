// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.1.9. The files that the sensor part of the audio processor asks for (SensorHost.h), in memory: they come in one piece, made by pack.py
// from Microsoft's sensor package of the machine's owner, and what the processor writes is kept until the system ends. Nothing of the
// running system's files can be reached from there.
//
// The piece: "SNSPACK1", how many, then for each a name of 120 bytes, its place and its size, then the contents. The names begin with config/,
// soc0/ or keep/; only what is under keep/ can be written.
#pragma once
extern "C" {
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/X1EFastRpcCore.h"
}
#include <string.h>

namespace surface8 {
struct SensorFiles {
    static constexpr unsigned most = 640, named = 120, handles = 32;
    struct Entry { char name[named]; uint32_t at, size; };
    struct File { char name[named]; const uint8_t *data; uint8_t *own; uint32_t size, room; };
    struct Open { File *file; uint32_t at; bool writes, ended; };
    struct Folder { bool used; unsigned next; char name[named]; };
    // GROW: new room, zeros; the old one is given back. With size 0: only that.
    void *(*grow)(void *old, uint32_t oldBytes, uint32_t bytes) = nullptr;
    File files[most]{};
    unsigned count = 0;
    Open open[handles]{};
    Folder folders[8]{};
    unsigned written = 0, refused = 0;
    X1EAppsStdOps ops{};

    bool load(const uint8_t *pack, uint32_t bytes)
    {
        uint32_t n = 0;
        if (bytes < 12 || memcmp(pack, "SNSPACK1", 8)) return false;
        memcpy(&n, pack + 8, 4);
        if (n > most - 64 || 12 + uint64_t(n) * sizeof(Entry) > bytes) return false;
        for (unsigned i = 0; i < n; ++i) {
            Entry e;
            memcpy(&e, pack + 12 + i * sizeof(Entry), sizeof(e));
            if (e.name[named - 1] || !e.name[0] || e.at > bytes || e.size > bytes - e.at) return false;
            memcpy(files[count].name, e.name, named);
            files[count].data = pack + e.at;
            files[count++].size = e.size;
        }
        setup();
        return true;
    }
    void empty() { for (unsigned i = 0; i < count; ++i) if (files[i].own) { (void)grow(files[i].own, files[i].room, 0); files[i].own = nullptr; } }

private:
    static bool begins(const char *s, const char *with) { return !strncmp(s, with, strlen(with)); }
    // The names on the other side. False: not a place of ours.
    static bool place(const char *path, char (&to)[named], bool &writes)
    {
        struct Rule { const char *from, *to; };
        static constexpr Rule rules[] = {{"/mnt/vendor/persist/sensors", "keep"}, {"/persist/sensors", "keep"}, {"/mnt/vendor/persist", "keep"}, {"/persist", "keep"},
            {"/vendor/etc/sensors/config", "config"}, {"/vendor/etc/sensors", "config"}, {"/odm/etc/sensors/config", "config"}, {"/etc/sensors/config", "config"},
            {"/sys/devices/soc0", "soc0"}};
        const char *rest = nullptr, *base = "config";
        for (const char *p = path; *p; ++p) if (p[0] == '.' && p[1] == '.') return false;
        if (path[0] != '/') rest = path;
        else for (const Rule &r : rules) {
            const size_t n = strlen(r.from);
            if (!strncmp(path, r.from, n) && (!path[n] || path[n] == '/')) { rest = path + n; base = r.to; break; }
        }
        if (!rest) return false;
        while (*rest == '/') ++rest;
        const size_t a = strlen(base), n = strlen(rest);
        if (a + n + 2 > named) return false;
        memset(to, 0, named);
        memcpy(to, base, a);
        if (n) { to[a] = '/'; memcpy(to + a + 1, rest, n); }
        writes = base[0] == 'k';
        return true;
    }
    File *find(const char *name) { for (unsigned i = 0; i < count; ++i) if (!strcmp(files[i].name, name)) return files + i; return nullptr; }
    bool folder(const char *name) const
    {
        const size_t n = strlen(name);
        if (!strcmp(name, "keep") || !strcmp(name, "config") || !strcmp(name, "soc0")) return true;
        for (unsigned i = 0; i < count; ++i) if (!strncmp(files[i].name, name, n) && files[i].name[n] == '/') return true;
        return false;
    }
    File *make(const char *name)
    {
        for (unsigned i = 0; i < count; ++i) if (!files[i].name[0]) { memcpy(files[i].name, name, named); return files + i; }
        if (count == most) return nullptr;
        memcpy(files[count].name, name, named);
        return files + count++;
    }
    bool room(File &f, uint32_t want)
    {
        if (f.own && f.room >= want) return true;
        if (want > 1u << 20) return false;
        const uint32_t bytes = (want + 1023) & ~1023u;
        auto *to = static_cast<uint8_t *>(grow(nullptr, 0, bytes));
        if (!to) return false;
        const uint8_t *from = f.own ? f.own : f.data;
        if (from && f.size) memcpy(to, from, f.size);
        if (f.own) (void)grow(f.own, f.room, 0);
        f.own = to; f.room = bytes; f.data = nullptr;
        return true;
    }
    Open *at(int h) { return h < 1 || h >= int(handles) || !open[h].file ? nullptr : open + h; }
    static const uint8_t *bytes(const File &f) { return f.own ? f.own : f.data; }
    void setup()
    {
        ops.ctx = this;
        ops.open_file = [](void *c, const char *path, const char *mode) {
            auto &s = *static_cast<SensorFiles *>(c);
            char name[named];
            bool mine = false, wants = false;
            for (const char *m = mode; *m; ++m) wants |= *m == 'w' || *m == 'a' || *m == '+';
            if (!place(path, name, mine) || (wants && !mine)) { ++s.refused; return -1; }
            File *f = s.find(name);
            if (!f && (mode[0] == 'w' || mode[0] == 'a')) f = s.make(name);
            if (!f) return -1;
            if (mode[0] == 'w') { f->size = 0; if (!s.room(*f, 1)) return -1; }
            for (unsigned h = 1; h < handles; ++h) if (!s.open[h].file) { s.open[h] = {f, mode[0] == 'a' ? f->size : 0, wants, false}; return int(h); }
            return -1;
        };
        ops.close_file = [](void *c, int h) { auto *o = static_cast<SensorFiles *>(c)->at(h); if (!o) return -1; *o = {}; return 0; };
        ops.read_file = [](void *c, int h, uint8_t *to, uint32_t n, uint32_t *got, int *eof) {
            auto *o = static_cast<SensorFiles *>(c)->at(h);
            if (!o) return -1;
            const uint32_t left = o->at < o->file->size ? o->file->size - o->at : 0;
            *got = left < n ? left : n;
            if (*got) memcpy(to, bytes(*o->file) + o->at, *got);
            o->at += *got;
            *eof = o->ended = *got < n;
            return 0;
        };
        ops.write_file = [](void *c, int h, const uint8_t *data, uint32_t n, uint32_t *done) {
            auto &s = *static_cast<SensorFiles *>(c);
            auto *o = s.at(h);
            if (!o || !o->writes || n > 1u << 20 || o->at > 1u << 20 || !s.room(*o->file, o->at + n)) return -1;
            if (o->at > o->file->size) memset(o->file->own + o->file->size, 0, o->at - o->file->size);
            memcpy(o->file->own + o->at, data, n);
            o->at += n;
            if (o->at > o->file->size) o->file->size = o->at;
            *done = n;
            ++s.written;
            return 0;
        };
        ops.seek_file = [](void *c, int h, int32_t to, uint32_t whence) {
            auto *o = static_cast<SensorFiles *>(c)->at(h);
            const int64_t base = !o ? 0 : whence == 1 ? o->at : whence == 2 ? o->file->size : 0;
            if (!o || whence > 2 || base + to < 0 || base + to > 1 << 20) return -1;
            o->at = uint32_t(base + to);
            o->ended = false;
            return 0;
        };
        ops.tell_file = [](void *c, int h, int32_t *pos) { auto *o = static_cast<SensorFiles *>(c)->at(h); if (!o) return -1; *pos = int32_t(o->at); return 0; };
        ops.len_file = [](void *c, int h, uint64_t *n) { auto *o = static_cast<SensorFiles *>(c)->at(h); if (!o) return -1; *n = o->file->size; return 0; };
        ops.eof_file = [](void *c, int h, int *eof) { auto *o = static_cast<SensorFiles *>(c)->at(h); if (!o) return -1; *eof = o->ended; return 0; };
        ops.open_dir = [](void *c, const char *path) {
            auto &s = *static_cast<SensorFiles *>(c);
            char name[named];
            bool mine;
            if (!place(path, name, mine)) { ++s.refused; return -1; }
            size_t n = strlen(name);
            while (n && name[n - 1] == '/') name[--n] = 0;
            if (!s.folder(name)) return -1;
            for (unsigned d = 1; d < 8; ++d) if (!s.folders[d].used) { s.folders[d].used = true; s.folders[d].next = 0; memcpy(s.folders[d].name, name, named); return int(d); }
            return -1;
        };
        ops.close_dir = [](void *c, int d) { auto &s = *static_cast<SensorFiles *>(c); if (d < 1 || d > 7 || !s.folders[d].used) return -1; s.folders[d].used = false; return 0; };
        ops.read_dir = [](void *c, int d, char *to, uint32_t room, uint32_t *ino, int *eof) {
            auto &s = *static_cast<SensorFiles *>(c);
            if (d < 1 || d > 7 || !s.folders[d].used || !room) return -1;
            Folder &f = s.folders[d];
            const size_t n = strlen(f.name);
            for (*eof = 0; f.next < s.count; ++f.next) {
                const char *name = s.files[f.next].name;
                if (strncmp(name, f.name, n) || name[n] != '/') continue;
                // The next part of the path; of a folder below only once, at its first file.
                const char *part = name + n + 1, *slash = strchr(part, '/');
                const size_t len = slash ? size_t(slash - part) : strlen(part);
                bool before = false;
                for (unsigned i = 0; slash && !before && i < f.next; ++i) before = !strncmp(s.files[i].name, name, n + 1 + len + 1);
                if (before || len + 1 > room) continue;
                memcpy(to, part, len);
                to[len] = 0;
                *ino = ++f.next;
                return 0;
            }
            *eof = 1;
            return 0;
        };
        ops.stat_path = [](void *c, const char *path, X1EFrpcStat *st) {
            auto &s = *static_cast<SensorFiles *>(c);
            char name[named];
            bool mine;
            if (!place(path, name, mine)) { ++s.refused; return -1; }
            const File *f = s.find(name);
            if (!f && !s.folder(name)) return -1;
            st->size = f ? f->size : 4096;
            st->mode = f ? 0100644 : 0040755;
            st->ino = f ? uint64_t(f - s.files) + 2 : 1;
            return 0;
        };
        ops.remove_path = [](void *c, const char *path) {
            auto &s = *static_cast<SensorFiles *>(c);
            char name[named];
            bool mine;
            File *f = place(path, name, mine) && mine ? s.find(name) : nullptr;
            if (!f) return -1;
            for (const Open &o : s.open) if (o.file == f) return -1;
            if (f->own) (void)s.grow(f->own, f->room, 0);
            *f = {};
            return 0;
        };
        ops.rename_path = [](void *c, const char *a, const char *b) {
            auto &s = *static_cast<SensorFiles *>(c);
            char x[named], y[named];
            bool v, w;
            if (!place(a, x, v) || !place(b, y, w) || !v || !w) return -1;
            File *f = s.find(x), *old = s.find(y);
            if (!f) return -1;
            if (old && old != f) { if (old->own) (void)s.grow(old->own, old->room, 0); *old = {}; }
            memcpy(f->name, y, named);
            return 0;
        };
        ops.log_call = [](void *, uint32_t, uint32_t, uint32_t, const char *, uint32_t) {};
    }
};
} // namespace surface8
