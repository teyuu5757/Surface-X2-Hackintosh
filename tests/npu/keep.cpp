// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Which translated networks the neural engine's service deletes (drivers/npu/user/patches/0008, 0009): in a folder of its own full of things that look alike.
#undef NDEBUG
#include "ane_bridge/X1EAneKeep.hpp"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <vector>
using namespace x1e_ane::keep;
static std::string root;
static constexpr int64_t now = 1830000000;      // some day in December 2027
static const auto nobody = [](const std::string &) { return false; };

static void file(const std::string &name, size_t bytes, int64_t when)
{
    const std::string p = root + "/" + name; const int fd = open(p.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644); assert(fd >= 0 && !ftruncate(fd, 0));
    std::vector<char> v(bytes, 1); assert(write(fd, v.data(), bytes) == ssize_t(bytes)); close(fd);
    const struct timespec t[2] = {{time_t(when), 0}, {time_t(when), 0}}; assert(!utimensat(AT_FDCWD, p.c_str(), t, 0));
}
static void dated(const std::string &name, int64_t when) { const struct timespec t[2] = {{time_t(when), 0}, {time_t(when), 0}}; assert(!utimensat(AT_FDCWD, (root + "/" + name).c_str(), t, AT_SYMLINK_NOFOLLOW)); }
static int64_t date(const std::string &name) { struct stat s; assert(!lstat((root + "/" + name).c_str(), &s)); return s.st_mtimespec.tv_sec; }
static bool there(const std::string &name) { struct stat s; return !lstat((root + "/" + name).c_str(), &s); }
static std::set<std::string> all() { std::set<std::string> r; DIR *d = opendir(root.c_str()); while (const dirent *e = readdir(d)) r.insert(e->d_name); closedir(d); return r; }
static Networks made(std::vector<std::pair<int64_t, uint64_t>> v) { Networks n; char c = 'a'; for (auto &x : v) n[std::string(1, c++)] = {x.second, x.first, false, true}; return n; }

int main(int, char **argv)
{
    constexpr uint64_t M = 1 << 20;
    {   // The choice alone. 30 days to the second; the oldest first; above 2 GiB earlier, but not what was used in the last day; a loaded one never.
        assert(choose({}, now).empty());
        assert(choose(made({{now - unusedFor + 1, M}}), now).empty() && choose(made({{now - unusedFor, M}}), now) == "a");
        assert(choose(made({{now - 40 * day, M}, {now - 50 * day, M}, {now, M}}), now) == "b");
        assert(choose(made({{now - 5 * day, 1024 * M}, {now - 6 * day, 1024 * M}}), now).empty() && choose(made({{now - 5 * day, 1024 * M}, {now - 6 * day, 1025 * M}}), now) == "b");
        assert(choose(made({{now - day + 1, 3000 * M}}), now).empty() && choose(made({{now - day, 3000 * M}}), now) == "a");
        auto n = made({{now - 50 * day, 3000 * M}, {now - 40 * day, M}, {now - 2 * day, M}}); n["a"].loaded = true; assert(choose(n, now) == "b"); n["b"].loaded = true; assert(choose(n, now) == "c"); n["c"].loaded = true; assert(choose(n, now).empty());
        // No clock, no choice; and a date that cannot be is none.
        for (const int64_t bad : {int64_t(0), int64_t(1796200000), firstTime - 1, int64_t(-5)}) assert(choose(made({{now - 50 * day, M}}), bad).empty() && choose(made({{bad, M}}), now).empty());
        assert(choose(made({{now + 1, M}}), now).empty());
    }
    root = std::string(argv[1]) + "/cache"; assert(!mkdir(root.c_str(), 0755));
    const int64_t old = now - 90 * day;
    // Four networks, and what looks like one.
    file("x1e_0011aa.x1ec", 50000, old); file("x1e_0011aa.url", 20, old);
    file("B-2_c.x1ec", 50000, old + 5); file("B-2_c.url", 20, old + 5); assert(!mkdir((root + "/B-2_c.mil").c_str(), 0755)); file("B-2_c.mil/model.mil", 100, old); file("B-2_c.mil/weight.bin", 90000, old);
    file("fresh.x1ec", 50000, now - day); file("fresh.url", 20, old);           // the younger of the two dates counts
    file("only.url", 20, old + 9);
    const char *const alike[] = {"gate_status.tsv", "gate_history.tsv", "gate_status.lock", "x1e_0011aa.x1ec.tmp", "x1e_0011aa.x1ec.old", ".x1ec", ".url", "with space.x1ec", "dot.dot.x1ec", "x1e_0011aaX1EC", "NAME.X1EC", "surface.log", "a;b.x1ec", "\xc3\xa4.x1ec", "x1e_0011aa"};
    for (const char *a : alike) file(a, 1000, old - 100);
    assert(!mkdir((root + "/esp_sub_12.d").c_str(), 0755)); file("esp_sub_12.d/sub.espresso.net", 10, old - 100); dated("esp_sub_12.d", old - 100);
    assert(!mkdir((root + "/folder.x1ec").c_str(), 0755)); dated("folder.x1ec", old - 100); file("plain.mil", 10, old - 100);
    // Links: one that is called like a network, and a folder behind a name of ours. What they lead to stays.
    const std::string outside = std::string(argv[1]) + "/outside"; assert(!mkdir(outside.c_str(), 0755)); { const std::string keep = root; root = outside; file("precious.bin", 10, old); file("precious.mil", 10, old); root = keep; }
    assert(!symlink((outside + "/precious.bin").c_str(), (root + "/link.x1ec").c_str()) && !symlink(outside.c_str(), (root + "/link.mil").c_str())); dated("link.x1ec", old - 200); dated("link.mil", old - 200);
    const auto before = all();
    const auto lost = [&](std::set<std::string> gone) { auto a = before; for (auto &g : gone) assert(a.erase(g)); assert(all() == a); };
    // With a clock that cannot be: nothing goes, and no date is changed.
    for (const int64_t bad : {int64_t(0), int64_t(1796200123)}) { assert(once(root.c_str(), bad, nobody).empty()); lost({}); assert(date("x1e_0011aa.x1ec") == old); }
    // The oldest, and only it, each time; not the one that is loaded.
    const auto two = [](const std::string &n) { return n == "x1e_0011aa"; };
    assert(once(root.c_str(), now, two) == "B-2_c"); lost({"B-2_c.x1ec", "B-2_c.url", "B-2_c.mil"});
    assert(once(root.c_str(), now, nobody) == "x1e_0011aa"); lost({"B-2_c.x1ec", "B-2_c.url", "B-2_c.mil", "x1e_0011aa.x1ec", "x1e_0011aa.url"});
    assert(once(root.c_str(), now, nobody) == "only");
    for (int i = 0; i < 3; ++i) assert(once(root.c_str(), now, nobody).empty());
    lost({"B-2_c.x1ec", "B-2_c.url", "B-2_c.mil", "x1e_0011aa.x1ec", "x1e_0011aa.url", "only.url"});
    { struct stat s; assert(!lstat((outside + "/precious.bin").c_str(), &s) && !lstat((outside + "/precious.mil").c_str(), &s)); }
    // Dates to come, from 1970 and from a start without a clock count as now, and from then on they age.
    const int64_t today = time(nullptr); assert(today > firstTime);
    for (const int64_t bad : {today + 400 * day, int64_t(5), int64_t(1796200000 + 3600)}) { file("odd.x1ec", 100, bad); file("odd.url", 5, bad); assert(once(root.c_str(), today, nobody) != "odd" && there("odd.x1ec") && llabs(date("odd.x1ec") - today) < 60 && llabs(date("odd.url") - today) < 60); }
    // A use is a new date, for both files and nothing else; a name that is none does nothing.
    file("odd.x1ec", 100, today - 29 * day); file("odd.url", 5, today - 29 * day); used(root.c_str(), "odd"); assert(llabs(date("odd.x1ec") - today) < 60 && llabs(date("odd.url") - today) < 60);
    used(root.c_str(), "../outside/precious"); used(root.c_str(), ""); used((root + "/nothing").c_str(), "odd"); used(root.c_str(), "never"); assert(!there("never.x1ec") && !there("never.url"));
    { const int fd = folder(AT_FDCWD, root.c_str()); remove(fd, "../outside/precious"); remove(fd, ""); remove(fd, "link"); close(fd); struct stat s; assert(!lstat((outside + "/precious.bin").c_str(), &s) && !lstat((outside + "/precious.mil").c_str(), &s)); }
    // A copy with something strange in it loses what is ours, and the folder stays.
    assert(!mkdir((root + "/odd.mil").c_str(), 0755)); file("odd.mil/model.mil", 10, old); file("odd.mil/notes.txt", 10, old); { const int fd = folder(AT_FDCWD, root.c_str()); remove(fd, "odd"); close(fd); } assert(!there("odd.x1ec") && !there("odd.mil/model.mil") && there("odd.mil/notes.txt"));
    // Folders for a copy that never came: all that are a day old, in one round, and no network less for it. Not a younger one, none with anything in it, no link, nothing that is not ours.
    for (const char *f : {"esp_01.mil", "esp_02.mil", "esp_03.mil", "young.mil", "hidden.mil", "inner.mil", "not ours.mil", "esp_04.d", "used.mil"}) assert(!mkdir((root + "/" + f).c_str(), 0755));
    file("hidden.mil/.x", 0, today); assert(!mkdir((root + "/inner.mil/deep").c_str(), 0755)); file("used.x1ec", 10, today); file("used.url", 10, today);
    for (const char *f : {"esp_01.mil", "esp_02.mil", "esp_03.mil", "hidden.mil", "inner.mil", "not ours.mil", "esp_04.d", "used.mil"}) dated(f, today - day);
    dated("young.mil", today - day + 60); assert(!symlink((root + "/esp_04.d").c_str(), (root + "/to.mil").c_str())); dated("to.mil", today - day);
    auto rest = all(); assert(once(root.c_str(), 1796200123, nobody).empty() && all() == rest);
    for (const char *f : {"esp_01.mil", "esp_02.mil", "esp_03.mil", "used.mil"}) assert(rest.erase(f));
    assert(once(root.c_str(), today, nobody).empty() && all() == rest); assert(once(root.c_str(), today, nobody).empty() && all() == rest);
    assert(once("/nowhere/at/all", now, nobody).empty());
    puts("PASS the translated networks: 30 days, 2 GiB, one at a time, never a loaded one, nothing but networks, and no harm from a wrong clock");
}
