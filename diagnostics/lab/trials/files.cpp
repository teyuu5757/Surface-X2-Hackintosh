// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Serves the sensor part of the processor from ~/sns: config/ is only read, keep/ is its own to write. Stays when the trial is over.
#include <dirent.h>
#include <errno.h>
#include <string>
#include "../Trial.h"
#include "../../../drivers/sensors/SensorHost.h"

using Host = surface8::SensorHost<Link, Start::Stream, Lab::Memory>;
static FILE *story;
static int chip = 693;

// The names that the other side uses, and where they are here. Nothing leads out of the two folders.
static bool place(const char *path, std::string &to, bool &writes)
{
    writes = false;
    if (strstr(path, "..")) return false;
    for (const char *p : {"/mnt/vendor/persist/sensors/", "/persist/sensors/", "/mnt/vendor/persist/", "/persist/"}) if (!strncmp(path, p, strlen(p))) {
        to = std::string("sns/keep/") + (path + strlen(p));
        return writes = true;
    }
    for (const char *p : {"/vendor/etc/sensors/config/", "/vendor/etc/sensors/", "/odm/etc/sensors/config/", "/etc/sensors/config/", "/sys/devices/soc0/"}) if (!strncmp(path, p, strlen(p))) {
        to = std::string(p[1] == 's' ? "sns/soc0/" : "sns/config/") + (path + strlen(p));
        return true;
    }
    if (!strcmp(path, "/vendor/etc/sensors/config") || !strcmp(path, "/vendor/etc/sensors")) { to = "sns/config"; return true; }
    if (!strcmp(path, "/persist/sensors") || !strcmp(path, "/mnt/vendor/persist/sensors")) { to = "sns/keep"; return writes = true; }
    if (path[0] != '/') { to = std::string("sns/config/") + path; return true; }
    return false;
}
static FILE *open_[64];
static DIR *folders[16];
static X1EAppsStdOps make()
{
    X1EAppsStdOps o{};
    o.open_file = [](void *, const char *path, const char *mode) {
        std::string to;
        bool writes = false;
        const bool wants = strpbrk(mode, "wa+");
        if (!place(path, to, writes) || (wants && !writes)) return -1;
        for (int i = 1; i < 64; ++i) if (!open_[i]) return (open_[i] = fopen(to.c_str(), mode)) ? i : -1;
        return -1;
    };
    o.close_file = [](void *, int f) { if (f < 1 || f > 63 || !open_[f]) return -1; fclose(open_[f]); open_[f] = nullptr; return 0; };
    o.read_file = [](void *, int f, uint8_t *to, uint32_t n, uint32_t *got, int *eof) {
        if (f < 1 || f > 63 || !open_[f]) return -1;
        *got = uint32_t(fread(to, 1, n, open_[f]));
        *eof = *got < n;
        return 0;
    };
    o.write_file = [](void *, int f, const uint8_t *data, uint32_t n, uint32_t *done) {
        if (f < 1 || f > 63 || !open_[f]) return -1;
        *done = uint32_t(fwrite(data, 1, n, open_[f]));
        return 0;
    };
    o.seek_file = [](void *, int f, int32_t to, uint32_t whence) { return f < 1 || f > 63 || !open_[f] ? -1 : fseek(open_[f], to, int(whence)); };
    o.tell_file = [](void *, int f, int32_t *pos) { if (f < 1 || f > 63 || !open_[f]) return -1; *pos = int32_t(ftell(open_[f])); return 0; };
    o.len_file = [](void *, int f, uint64_t *n) {
        struct stat s;
        if (f < 1 || f > 63 || !open_[f] || fflush(open_[f]) || fstat(fileno(open_[f]), &s)) return -1;
        *n = uint64_t(s.st_size);
        return 0;
    };
    o.eof_file = [](void *, int f, int *eof) { if (f < 1 || f > 63 || !open_[f]) return -1; *eof = feof(open_[f]) != 0; return 0; };
    o.open_dir = [](void *, const char *path) {
        std::string to;
        bool writes;
        if (!place(path, to, writes)) return -1;
        for (int i = 1; i < 16; ++i) if (!folders[i]) {
            folders[i] = opendir(to.c_str());
            if (!folders[i] && story) fprintf(story, "%s: %s\n", to.c_str(), strerror(errno));
            return folders[i] ? i : -1;
        }
        return -1;
    };
    o.close_dir = [](void *, int d) { if (d < 1 || d > 15 || !folders[d]) return -1; closedir(folders[d]); folders[d] = nullptr; return 0; };
    o.read_dir = [](void *, int d, char *name, uint32_t room, uint32_t *ino, int *eof) {
        if (d < 1 || d > 15 || !folders[d]) return -1;
        const dirent *e = readdir(folders[d]);
        *eof = !e;
        if (e) { strlcpy(name, e->d_name, room); *ino = uint32_t(e->d_ino); }
        return 0;
    };
    o.stat_path = [](void *, const char *path, X1EFrpcStat *s) {
        std::string to;
        bool writes;
        struct stat t;
        if (!place(path, to, writes) || stat(to.c_str(), &t)) return -1;
        s->size = uint64_t(t.st_size); s->mode = t.st_mode; s->ino = t.st_ino;
        return 0;
    };
    o.remove_path = [](void *, const char *path) { std::string to; bool w; return place(path, to, w) && w ? unlink(to.c_str()) : -1; };
    o.rename_path = [](void *, const char *a, const char *b) {
        std::string x, y;
        bool v, w;
        return place(a, x, v) && place(b, y, w) && v && w ? rename(x.c_str(), y.c_str()) : -1;
    };
    o.log_call = [](void *, uint32_t handle, uint32_t method, uint32_t scalars, const char *info, uint32_t rc) {
        if (story) { fprintf(story, "%10.1f %u.%u %#x %s -> %#x\n", now(), handle, method, scalars, info ? info : "", rc); fflush(story); }
    };
    return o;
}

extern "C" int trial(Bench &b, int argc, char **argv)
{
    if (b.kept[2]) {
        auto *h = static_cast<Host *>(b.kept[2]);
        printf("serving since before: %u questions, %s, %d, result %#x\n", h->asked, h->listening ? "listening" : "ended", h->why, h->result);
        return h->why;
    }
    if (argc > 1) chip = atoi(argv[1]);
    for (const char *d : {"sns/soc0", "sns/keep", "sns/keep/registry", "sns/keep/registry/registry"}) mkdir(d, 0755);
    const struct { const char *name; std::string text; } soc[] = {{"hw_platform", "CRD"}, {"platform_subtype", "0"}, {"platform_subtype_id", "0"},
        {"platform_version", "65536"}, {"soc_id", std::to_string(chip)}, {"revision", "1.0"}, {"platform_family", "161"}};
    for (const auto &s : soc) if (FILE *f = fopen((std::string("sns/soc0/") + s.name).c_str(), "w")) { fprintf(f, "%s\n", s.text.c_str()); fclose(f); }
    story = fopen("sns.log", "w");
    static const X1EAppsStdOps files = make();
    const auto tables = b.lab.memory(8 * 4096), memory = b.lab.memory(256 * 1024);
    auto *way = new Start::Stream{b.dsp.registers, reinterpret_cast<volatile uint64_t *>(tables.data), tables.at, 8};
    int rc = int(way->map(Host::at, memory.at, memory.bytes, Start::Stream::Plain));
    if (!rc) rc = int(way->open());
    if (!rc) rc = int(way->route(0x1003, 0x80));
    if (!rc) rc = int(way->route(0x1063, 0x20));
    if (rc) { printf("way: %d\n", rc); way->close(); return rc; }
    b.kept[3] = way;
    auto *h = new Host{b.talk, files, memory};
    b.kept[2] = h;
    rc = h->open();
    printf("sensor part: %d, result %#x\n", rc, h->result);
    b.faults("files", way);
    if (rc) return rc;
    b.tick = [](Bench &b) { auto *h = static_cast<Host *>(b.kept[2]); return h->listening ? h->step() : 0; };
    const double until = now() + 6000;
    while (!rc && now() < until) { rc = b.step(); usleep(100); }
    printf("%u questions after 6 s, %s, %d, result %#x\n", h->asked, h->listening ? "listening" : "ended", h->why, h->result);
    b.faults("files", way);
    return rc;
}
