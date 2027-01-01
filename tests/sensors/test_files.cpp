// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The sensors' files in memory (SensorFiles.h): what may be read, what may be written, and that nothing leads elsewhere.
#include "../../drivers/sensors/SensorFiles.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <set>
#include <string>
#include <vector>
using surface8::SensorFiles;
static long held;
int main()
{
    const std::vector<std::pair<std::string, std::string>> all = {{"config/json.lst", "a\nb\n"}, {"config/sub/x.json", "{}"}, {"config/sub/y.json", "{1}"}, {"keep/registry/registry/one", "1"}, {"soc0/soc_id", "693\n"}};
    std::vector<uint8_t> pack = {'S', 'N', 'S', 'P', 'A', 'C', 'K', '1', uint8_t(all.size()), 0, 0, 0};
    std::string data;
    for (const auto &f : all) {
        SensorFiles::Entry e{};
        strncpy(e.name, f.first.c_str(), sizeof(e.name) - 1);
        e.at = uint32_t(12 + all.size() * sizeof(e) + data.size());
        e.size = uint32_t(f.second.size());
        pack.insert(pack.end(), reinterpret_cast<uint8_t *>(&e), reinterpret_cast<uint8_t *>(&e + 1));
        data += f.second;
    }
    pack.insert(pack.end(), data.begin(), data.end());
    for (size_t n = 0; n < pack.size(); n += 7) { std::vector<uint8_t> part(pack.begin(), pack.begin() + long(n)); auto *s = new SensorFiles; assert(!s->load(part.data(), uint32_t(n))); delete s; }
    auto *s = new SensorFiles;
    s->grow = [](void *old, uint32_t, uint32_t n) -> void * { if (old) { free(old); --held; } if (!n) return nullptr; ++held; return calloc(1, n); };
    assert(s->load(pack.data(), uint32_t(pack.size())));
    auto &o = s->ops;
    auto read = [&](const char *path) -> std::string {
        const int h = o.open_file(o.ctx, path, "r");
        if (h < 0) return "-";
        std::string r;
        for (int eof = 0; !eof;) { uint8_t b[3]; uint32_t n = 0; assert(!o.read_file(o.ctx, h, b, 3, &n, &eof)); r.append(reinterpret_cast<char *>(b), n); }
        uint64_t len = 0;
        assert(!o.len_file(o.ctx, h, &len) && len == r.size() && !o.close_file(o.ctx, h) && o.close_file(o.ctx, h));
        return r;
    };
    assert(read("/vendor/etc/sensors/config/json.lst") == "a\nb\n" && read("json.lst") == "a\nb\n" && read("/sys/devices/soc0/soc_id") == "693\n" && read("/persist/sensors/registry/registry/one") == "1");
    for (const char *p : {"/etc/passwd", "/vendor/etc/sensors/config/../../../../etc/passwd", "/vendor/etc/sensors/configs/x", "/persistent/x", "nothing"}) assert(read(p) == "-");
    // Written only where it may, over what was there, with holes as zeros.
    assert(o.open_file(o.ctx, "/vendor/etc/sensors/config/json.lst", "w") < 0 && o.open_file(o.ctx, "/sys/devices/soc0/new", "w") < 0);
    uint32_t n = 0;
    int h = o.open_file(o.ctx, "/persist/sensors/registry/registry/one", "r+");
    assert(h > 0 && !o.seek_file(o.ctx, h, 4, 0) && !o.write_file(o.ctx, h, reinterpret_cast<const uint8_t *>("xy"), 2, &n) && n == 2 && !o.close_file(o.ctx, h));
    assert(read("/persist/sensors/registry/registry/one") == std::string("1\0\0\0xy", 6));
    h = o.open_file(o.ctx, "/mnt/vendor/persist/sensors/registry/temp", "w");
    std::string big(5000, 'q');
    assert(h > 0 && !o.write_file(o.ctx, h, reinterpret_cast<const uint8_t *>(big.data()), 5000, &n) && o.seek_file(o.ctx, h, -9000, 1) && o.remove_path(o.ctx, "/persist/sensors/registry/temp") && !o.close_file(o.ctx, h));
    assert(!o.rename_path(o.ctx, "/persist/sensors/registry/temp", "/persist/sensors/registry/registry/one") && read("/persist/sensors/registry/registry/one") == big && read("/persist/sensors/registry/temp") == "-");
    assert(o.rename_path(o.ctx, "/persist/sensors/registry/registry/one", "/vendor/etc/sensors/config/z") && o.remove_path(o.ctx, "/vendor/etc/sensors/config/json.lst"));
    auto list = [&](const char *path) { std::set<std::string> r; const int d = o.open_dir(o.ctx, path); if (d < 0) return r; for (int eof = 0;;) { char name[64]; uint32_t ino; assert(!o.read_dir(o.ctx, d, name, 64, &ino, &eof)); if (eof) break; assert(r.insert(name).second); } o.close_dir(o.ctx, d); return r; };
    assert((list("/vendor/etc/sensors/config") == std::set<std::string>{"json.lst", "sub"}) && (list("/vendor/etc/sensors/config/sub/") == std::set<std::string>{"x.json", "y.json"}) && list("/persist/sensors/registry") == std::set<std::string>{"registry"} && list("/etc").empty());
    X1EFrpcStat st{};
    assert(!o.stat_path(o.ctx, "/persist/sensors/registry", &st) && (st.mode & 0170000) == 0040000 && !o.stat_path(o.ctx, "/persist/sensors/registry/registry/one", &st) && st.size == 5000 && o.stat_path(o.ctx, "/etc", &st));
    assert(!o.remove_path(o.ctx, "/persist/sensors/registry/registry/one"));
    for (unsigned i = 0; i < 2000; ++i) { char p[64]; snprintf(p, sizeof(p), "/persist/f%u", i); h = o.open_file(o.ctx, p, "w"); if (h > 0) o.close_file(o.ctx, h); }
    assert(s->count == SensorFiles::most);
    s->empty();
    assert(!held);
    delete s;
    printf("PASS\n");
}
