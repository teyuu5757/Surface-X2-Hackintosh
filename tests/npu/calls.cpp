// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Programs use the NPU (drivers/npu: NpuCalls.h, NpuSession.h, NpuListener.h) on the machine of Machine.h, whose NPU runs their programs, asks them
// for files, and calculates (Programs.h). Several at once, with threads; then everything that may go wrong. After each case all memory is back,
// and the SMMU knows no session any more.
#include "Run.h"
#include <random>

struct Files {
    static constexpr unsigned count = 8;
    std::map<std::string, std::vector<uint8_t>> all;
    const std::vector<uint8_t> *file[count]{};
    unsigned failing = 0;
    int open(const char *name)
    {
        const auto i = all.find(name);
        assert(!strchr(name, '/') && name[0] != '.');
        for (unsigned k = 0; i != all.end() && k < count; ++k) if (!file[k]) { file[k] = &i->second; return int(k); }
        return -1;
    }
    uint64_t size(int i) const { return file[i]->size(); }
    int read(int i, uint64_t at, void *to, uint32_t n) const { assert(at + n <= file[i]->size()); memcpy(to, file[i]->data() + at, n); return failing; }
    void close(int i) { assert(file[i]); file[i] = nullptr; }
};
using Listener = NpuListener<Machine, Files>;
static std::vector<uint8_t> noise(size_t n, unsigned seed) { std::mt19937 r(seed); std::vector<uint8_t> v(n); for (auto &b : v) b = uint8_t(r()); return v; }

// The system around: the driver's thread, which looks now and then, and the listener's.
struct System {
    Machine m{npu};
    Run r{m};
    Files files;
    std::unique_ptr<Listener> listener;
    std::atomic<bool> stop{false}, ready{false};
    std::thread looks, listens;
    size_t before = 0;
    int lent = 0;
    explicit System(const char *broken = "")
    {
        images(m);
        m.shell = noise(300001, 1);
        m.expected["libtest.so"] = noise(171840, 2);
        files.all["oemconfig.so"] = noise(100000, 3);
        assert(!r.go());
        m.broken = broken;
        listener.reset(new Listener(r.calls, files));
        looks = std::thread([this] { while (!stop) { (void)r.calls.look(); m.pause(100); std::this_thread::sleep_for(std::chrono::microseconds(20)); } });
        listens = std::thread([this] { listener->run(r.memory.data, r.memoryAt, [](void *s) { static_cast<System *>(s)->ready = true; }, this); });
        wait([this] { return ready || listener->step == Listener::Ended; });
        before = Machine::taken;
        lent = m.lent;
    }
    template<class F> void wait(F f)
    {
        for (unsigned i = 0;; ++i) { { Machine::Lock l(Machine::core); if (f()) return; } assert(i < 200000); std::this_thread::sleep_for(std::chrono::microseconds(50)); }
    }
    // Nothing is left of any session.
    void clean()
    {
        Machine::Lock l(Machine::core);
        if (Machine::taken != before || m.lent != lent) printf("left: %zu bytes, %d pieces\n%s", Machine::taken - before, m.lent - lent, m.said.c_str());
        assert(Machine::taken == before && m.lent == lent && !r.calls.left && !m.held);
        unsigned entries = 0, banks = 0;
        for (unsigned i = 0; i < 64; ++i) entries += m.reg[Machine::Smmu][0x800 + 4 * i] >> 31;
        for (unsigned i = 0; i < 111; ++i) banks += m.reg[Machine::Smmu][4096 * (128 + i)] & 1;
        assert(entries == 4 && banks == 2);
        for (const auto &p : r.calls.place) assert(p.state == Calls::Free || p.owner == Listener::client);
    }
    ~System()
    {
        r.calls.stop();
        listens.join();
        stop = true;
        looks.join();
        for (auto &f : files.file) assert(!f);
    }
};

// A program as upstream's library makes it: a session, a thread for the NPU's wishes, a module.
struct User {
    System &s;
    std::unique_ptr<Session> session;
    std::thread hears;
    uint8_t *lists = nullptr;
    unsigned fetched = 0;
    int listened = 0;
    std::map<int, std::pair<const std::vector<uint8_t> *, size_t>> open;
    User(System &sys, unsigned n, uint32_t who) : s(sys), session(new Session(sys.r.calls)) { session->coherent = false; assert(!session->open(n, who)); }
    using A = Session::Argument;
    int call(uint32_t handle, uint32_t method, unsigned in, unsigned out, std::vector<A> a, int32_t &result, unsigned limit = 20000, unsigned handles = 0)
    {
        if (!session->enter()) return Closed;
        const int rc = session->call(handle, x1e_cdsp_scalars(0, method, in, out, handles, 0), a.data(), limit, result);
        session->leave();
        return rc;
    }
    int begin(int32_t &result, uint32_t memory = 0)
    {
        const size_t n = s.m.shell.size();
        uint8_t *p = s.m.some(n);
        memcpy(p, s.m.shell.data(), n);
        auto pages = s.m.of(p, (n + 4095) & ~size_t(4095));
        pages.whole = true;
        assert(session->enter());
        const int rc = session->begin(pages, uint32_t(n), 8, 0, memory, "a program with a name longer than there is room for", result);
        session->leave();
        return rc;
    }
    void listen()
    {
        X1EAppsStdOps ops{};
        ops.ctx = this;
        ops.open_file = [](void *c, const char *name, const char *) {
            auto &u = *static_cast<User *>(c);
            const auto i = u.s.m.expected.find(name);
            if (i == u.s.m.expected.end()) return -1;
            u.open[int(++u.fetched)] = {&i->second, 0};
            return int(u.fetched);
        };
        ops.close_file = [](void *c, int fd) { return static_cast<User *>(c)->open.erase(fd) ? 0 : -1; };
        ops.read_file = [](void *c, int fd, uint8_t *to, uint32_t most, uint32_t *n, int *end) {
            auto &f = static_cast<User *>(c)->open.at(fd);
            *n = uint32_t(std::min<size_t>(most, f.first->size() - f.second));
            memcpy(to, f.first->data() + f.second, *n);
            f.second += *n;
            *end = f.second == f.first->size();
            return 0;
        };
        int32_t result = 0;
        assert(!call(7, 5, 0, 0, {}, result) && !result);
        // Its wishes and the answers lie in lent memory, so that they may be long.
        constexpr uint32_t wishRoom = 16384, answerRoom = 512 * 1024;
        lists = s.m.some(wishRoom + answerRoom);
        uint32_t wishId = 0, answerId = 0;
        uint64_t at = 0;
        auto w = s.m.of(lists, wishRoom), a = s.m.of(lists + wishRoom, answerRoom);
        assert(!session->lend(w, wishRoom, 0, wishId, at) && !session->lend(a, answerRoom, 0, answerId, at));
        hears = std::thread([this, ops, wishId, answerId] {
            uint32_t which = 0, said = ~0u, bytes = 0;
            for (;;) {
                uint32_t last[4] = {which, said, bytes, wishRoom}, now[4]{};
                int32_t result = 0;
                listened = call(7, 6, 2, 2, {{0, 0, 16, last}, {bytes ? answerId : 0, 0, bytes, nullptr}, {0, 0, 16, now}, {wishId, 0, wishRoom, nullptr}}, result, 1);
                if (listened || result) return;
                which = now[0];
                said = x1e_frpc_dispatch_reverse(&ops, now[1], now[2], lists, now[3], lists + wishRoom, answerRoom, &bytes);
            }
        });
    }
    int load(const char *uri = "file:///libtest.so?test_handle_invoke&_modver=1.0")
    {
        const uint32_t n = uint32_t(strlen(uri)) + 1;
        uint32_t in[2] = {n, 128}, out[2]{};
        char error[128]{};
        int32_t result = -1;
        const int rc = call(0, 0, 2, 2, {{0, 0, 8, in}, {0, 0, n, const_cast<char *>(uri)}, {0, 0, 8, out}, {0, 0, 128, error}}, result);
        return rc ? rc : result ? result : out[1] ? int(out[1]) : out[0] == Machine::module ? 0 : -1;
    }
    void whole() { int32_t result = -1; assert(!begin(result) && !result); listen(); assert(!load()); }
    void end()
    {
        session->end();
        if (hears.joinable()) { hears.join(); assert(listened == Closed || listened == Stopped || listened == Broken); }
        if (lists) s.m.none(lists, 16384 + 512 * 1024);
        lists = nullptr;
    }
    ~User() { end(); }
    // What a thread of a program does all the time.
    void work(unsigned seed, unsigned times)
    {
        std::mt19937 r(seed);
        for (unsigned i = 0; i < times; ++i) {
            int32_t result = -1;
            if (r() % 3) {
                auto in = noise(1 + r() % 9000, r());
                std::vector<uint8_t> out(in.size(), 0xcc);
                assert(!call(Machine::module, Machine::Turn, 1, 1, {{0, 0, in.size(), in.data()}, {0, 0, out.size(), out.data()}}, result) && !result);
                for (size_t k = 0; k < in.size(); ++k) assert(out[k] == (in[k] ^ 0x5a));
                continue;
            }
            // Three pieces of one lent buffer, which begins in the middle of a page of the system; and the result goes over what was there.
            const size_t n = 1 + r() % 50000, skip[3] = {r() % 5000, r() % 5000, r() % 5000}, one = 65536, all = 3 * one;
            uint8_t *p = s.m.some(all + 4096);
            const auto old = noise(all, r());
            memcpy(p + 4096, old.data(), all);
            auto pages = s.m.of(p + 4096, all);
            uint32_t id = 0, by = r() % 256;
            uint64_t at = 0;
            assert(!session->lend(pages, all, 0, id, at) && !(at & 4095));
            for (unsigned again = 0; again < 2; ++again) {
                assert(!call(Machine::module, Machine::Add, 3, 1, {{0, 0, 4, &by}, {id, skip[0], n, nullptr}, {id, one + skip[1], n, nullptr}, {id, 2 * one + skip[2], n, nullptr}}, result) && !result);
                for (size_t k = 0; k < all; ++k) {
                    const bool there = k >= 2 * one + skip[2] && k < 2 * one + skip[2] + n;
                    const size_t q = k - 2 * one - skip[2];
                    assert(p[4096 + k] == (there ? uint8_t(p[4096 + skip[0] + q] + p[4096 + one + skip[1] + q] + by) : old[k]));
                }
                p[4096 + skip[0]] ^= 1;                     // a new question in the same memory
                by = r() % 256;
                memcpy(p + 4096 + 2 * one, old.data() + 2 * one, one);
                p[4096 + skip[0]] ^= 1;
            }
            assert(!session->drop(id) && session->drop(id) == Bad);
            s.m.none(p, all + 4096);
        }
    }
};

int main()
{
    unsigned cases = 0;
    const auto done = [&](const char *what) { ++cases; if (getenv("SAY")) { printf("%s\n", what); fflush(stdout); } };
    // Its own part: it finds files by their name alone, only to read; what is not there is told.
    {
        System s;
        auto &p = s.m.programs.at(1);
        assert(s.listener->step == Listener::Listening && s.m.attached == 3);
        const auto ask = [&](Machine::Wish w) {
            uint32_t n;
            { Machine::Lock l(Machine::core); n = s.m.wishesTold; p.wishes.push_back(w); s.m.lastResult = ~1u; }
            s.wait([&] { return s.m.wishesTold > n && !p.waiting && p.question; });
            return s.m.lastResult;
        };
        const auto word = [&](unsigned at) { uint32_t v; memcpy(&v, &s.m.lastAnswer.at(at), 4); return v; };
        for (const char *path : {"oemconfig.so", "/dsp/cdsp/oemconfig.so", "../../oemconfig.so;/other/x"}) {
            assert(ask(Machine::wishFileNewly(path)) && s.m.lastResult == 0x14);
            assert(!ask(Machine::wishFile(path)));
            const uint32_t fd = word(8);
            std::vector<uint8_t> got;
            for (bool end = false; !end;) {
                assert(!ask(Machine::wish(1, 4, 2, {Machine::words({fd, 30001})})));
                got.insert(got.end(), s.m.lastAnswer.begin() + 24, s.m.lastAnswer.begin() + 24 + word(8));
                end = word(12);
            }
            assert(got == s.files.all["oemconfig.so"] && !ask(Machine::wish(1, 3, 0, {Machine::words({fd})})) && ask(Machine::wish(1, 3, 0, {Machine::words({fd})})));
        }
        for (const char *path : {"testsig-0x1.so", "/etc/passwd", "..", ".hidden", "a/", "", "x y", "a\\b", "0123456789012345678901234567890123456789012345678901234567890123456789"}) assert(ask(Machine::wishFile(path)));
        assert(!strcmp(s.listener->missed, "testsig-0x1.so") && s.listener->misses == 9);
        assert(ask(Machine::wish(1, 0, 1, {Machine::words({13, 2}), Machine::text("oemconfig.so"), Machine::text("w")})));
        assert(ask(Machine::wish(1, 4, 2, {Machine::words({7, 100})})) && ask(Machine::wish(1, 4, 2, {Machine::words({~0u, 100})})) && ask(Machine::wish(5, 4, 2, {Machine::words({1, 100})})));
        // Whether a file is there is asked without leaving it open.
        for (unsigned i = 0; i < 10; ++i) { assert(!ask(Machine::wish(1, 22, 1, {Machine::words({13}), Machine::text("oemconfig.so")})) && s.m.lastAnswer.at(8) == 1); }
        assert(!ask(Machine::wish(1, 22, 1, {Machine::words({9}), Machine::text("nothing.so")})) && s.m.lastAnswer.at(8) == 0);
        // More files than there is room for, and they are closed at the end.
        for (unsigned i = 0; i < 8; ++i) assert(!ask(Machine::wishFile("oemconfig.so")));
        assert(ask(Machine::wishFile("oemconfig.so")));
        done("its own part");
    }
    // One that never lets itself be attached, and one that does not want a listener.
    { System s("deaf"); assert(!s.ready && s.listener->why == 0 && uint32_t(s.listener->result) == 0x80000405); done("deaf"); }
    // One program, then four at once with three threads each.
    {
        System s;
        for (unsigned round = 0; round < 3; ++round) {
            User u(s, 2 + round * 5, 100 + round);
            u.whole();
            u.work(round, 40);
            u.end();
            s.clean();
        }
        std::vector<std::unique_ptr<User>> all;
        const unsigned numbers[] = {2, 8, 12, 14};
        for (const unsigned n : numbers) all.emplace_back(new User(s, n, 200 + n));
        std::vector<std::thread> threads;
        for (auto &u : all) threads.emplace_back([&u] { u->whole(); std::vector<std::thread> t; for (unsigned k = 0; k < 3; ++k) t.emplace_back([&u, k] { u->work(1000 * k + 7, 25); }); for (auto &x : t) x.join(); });
        for (auto &t : threads) t.join();
        assert(s.m.made == 7 && !s.r.calls.odd && !s.r.calls.late);
        // Each sees its own memory at the same address.
        for (unsigned i = 0; i < 4; ++i) for (unsigned k = 0; k < i; ++k) {
            const uint64_t a = all[i]->session->controlAt & 0xffffffff;
            assert(s.m.walk(0x2400 | numbers[i], a) != s.m.walk(0x2400 | numbers[k], a) && s.m.walk(0x1960 | numbers[i], a) == s.m.walk(0x19c0 | numbers[i], a));
        }
        threads.clear();
        for (auto &u : all) threads.emplace_back([&u] { u->end(); });
        for (auto &t : threads) t.join();
        s.clean();
        assert(s.m.endedCount == 7);
        done("programs at once");
    }
    // What a program may not do, and memory that may only be read.
    {
        System s;
        User u(s, 3, 300);
        int32_t result = 0;
        uint32_t v = 0, w = 0;
        assert(u.call(0, 0, 0, 0, {}, result) == NoWay);
        u.whole();
        assert(u.call(1, 1, 1, 0, {{0, 0, 4, &v}}, result) == NotAllowed && u.call(1, 0, 0, 0, {}, result) == NotAllowed);
        assert(u.begin(result) == InUse);
        assert(u.call(Machine::module, Machine::Turn, 9, 9, std::vector<User::A>(18), result) == Bad);
        std::vector<uint8_t> big(Session::slotBytes);
        assert(u.call(Machine::module, Machine::Turn, 1, 1, {{0, 0, big.size(), big.data()}, {0, 0, 4, &v}}, result) == Bad);
        assert(u.call(Machine::module, 30, 0, 0, {}, result) == Fine && result == 0x14);
        assert(u.call(Machine::module + 1, 1, 0, 0, {}, result) == Fine && uint32_t(result) == 0x8000040d);
        uint8_t *p = s.m.some(65536);
        const auto data = noise(65536, 9);
        memcpy(p, data.data(), 65536);
        auto fixed = s.m.of(p, 65536, true), own = s.m.of(p, 65536), wrong = s.m.of(p, 65536);
        uint32_t id = 0, only = 0;
        uint64_t at = 0, onlyAt = 0, leaf = 0;
        assert(!u.session->lend(fixed, 65536, 0, id, at));
        for (uint32_t o = 0; o < 65536; o += 4096) assert(s.m.walk(0x2403, (at & 0xffffffff) + o, &leaf) && leaf & 0x80);
        std::vector<uint8_t> out(65536);
        // It goes out of the caches as a whole, but only the first time.
        for (const bool again : {false, true}) {
            const uint64_t before = s.m.synced;
            assert(!u.call(Machine::module, Machine::Turn, 1, 1, {{id, 0, 60000, nullptr}, {0, 0, 10, out.data()}}, result) && !result && out[9] == (data[9] ^ 0x5a));
            assert((s.m.synced - before < 60000) == again);
        }
        assert(!u.call(Machine::module, Machine::Turn, 1, 1, {{id, 0, 60000, nullptr}, {0, 0, 60000, out.data()}}, result) && !result && out[59999] == (data[59999] ^ 0x5a));
        assert(u.call(Machine::module, Machine::Turn, 1, 1, {{0, 0, 4, &v}, {id, 0, 4, nullptr}}, result) == Bad);
        for (const auto &[offset, bytes] : {std::pair<uint64_t, uint64_t>{65536, 1}, {65537, 0}, {0, 65537}, {~0ull, 2}, {4, ~0ull}})
            assert(u.call(Machine::module, Machine::Turn, 1, 1, {{id, offset, bytes, nullptr}, {0, 0, 4, &v}}, result) == Bad);
        assert(u.call(Machine::module, Machine::Turn, 1, 1, {{id + 77, 0, 4, nullptr}, {0, 0, 4, &v}}, result) == Bad);
        assert(u.session->lend(wrong, 65536, Session::ReadOnly | Session::NpuOnly, only, onlyAt) == Bad);
        // Handles: whole buffers, told by a number.
        s.m.handleBytes = 65536;
        uint64_t sum = 0, want = 0;
        for (unsigned i = 100; i < 5100; ++i) want += data[i];
        assert(!u.call(Machine::module, Machine::Handles, 0, 1, {{0, 0, 8, &sum}, {id, 100, 5000, nullptr}}, result, 20000, 1) && sum == want);
        assert(u.call(Machine::module, Machine::Handles, 0, 1, {{0, 0, 8, &sum}, {0, 0, 5000, &v}}, result, 20000, 1) == Bad);
        // Memory that only the NPU touches is written out once and never fetched.
        assert(!u.session->lend(own, 65536, Session::NpuOnly, only, onlyAt));
        assert(!u.call(Machine::module, Machine::Turn, 1, 1, {{0, 0, 4, &v}, {only, 8, 4, nullptr}}, result) && !memcmp(p, data.data(), 65536));
        assert(!u.call(Machine::module, Machine::Turn, 1, 1, {{only, 8, 4, nullptr}, {0, 0, 4, &w}}, result) && w == v);
        // What is taken back is out of the NPU's reach at once, although the SMMU has just used it.
        assert(s.m.walk(0x2403, at & 0xffffffff) && !u.session->drop(id) && !s.m.walk(0x2403, at & 0xffffffff) && !u.session->drop(only));
        // No memory for a table: nothing of that buffer is left behind, and what was there works on.
        const auto addresses = [&] { unsigned n = 0; for (const auto &x : u.session->space.addresses.slots) n += x.used; return n; };
        const unsigned had = addresses();
        std::vector<uint32_t> some;
        constexpr uint32_t large = 5u << 20;
        uint8_t *q = s.m.some(large);
        { Machine::Lock l(Machine::core); s.m.leaves = 1; }
        for (int rc = 0; !rc;) {
            auto x = s.m.of(q, large);
            const unsigned was = addresses();
            rc = u.session->lend(x, large, 0, id, at);
            if (!rc) { some.push_back(id); continue; }
            assert(rc == NoMemory && addresses() == was && !some.empty() && some.size() < 5);
        }
        { Machine::Lock l(Machine::core); s.m.leaves = ~size_t(0); }
        for (const auto i : some) assert(!u.session->drop(i));
        assert(addresses() == had);
        s.m.none(q, large);
        // As many buffers as there is room for: the listener has two of them, and four pieces lie in the addresses beside.
        std::vector<uint32_t> ids;
        for (int rc = 0; !rc;) { auto x = s.m.of(p, 4096); rc = u.session->lend(x, 4096, 0, id, at); if (!rc) ids.push_back(id); else assert(rc == Full || rc == NoMemory); }
        assert(ids.size() >= 250);
        for (const auto i : ids) assert(!u.session->drop(i));
        // What the NPU was refused is told at the end.
        { Machine::Lock l(Machine::core); const unsigned bank = u.session->space.way.base(); s.m.reg[Machine::Smmu][bank + 0x58] = 2; s.m.reg[Machine::Smmu][bank + 0x60] = 0x12345000; }
        u.end();
        assert(s.m.said.find("npu session=3 refused=2 at=12345000") != std::string::npos);
        s.m.none(p, 65536);
        s.clean();
        done("limits");
    }
    // Answers that come too late or never: that memory is not used again until the NPU is done with it.
    {
        System s;
        User u(s, 4, 400);
        u.whole();
        int32_t result = 0;
        uint32_t wait = Machine::OnlyLater, v = 0;
        assert(u.call(Machine::module, Machine::Slowly, 1, 1, {{0, 0, 4, &wait}, {0, 0, 4, &v}}, result, 10) == TooLate && !v && !s.r.calls.late && s.r.calls.left == 1);
        s.m.release();
        s.wait([&] { return s.r.calls.late == 1 && !s.r.calls.left; });
        wait = 5000;
        assert(!u.call(Machine::module, Machine::Slowly, 1, 1, {{0, 0, 4, &wait}, {0, 0, 4, &v}}, result, 100) && v == 0x600d);
        uint8_t *p = s.m.some(16384);
        auto pages = s.m.of(p, 16384);
        uint32_t id = 0;
        uint64_t at = 0;
        assert(!u.session->lend(pages, 16384, 0, id, at));
        // What never ends keeps its thread on the NPU: this one would wait for it with its next call, others go on.
        std::thread([&] { assert(u.call(Machine::module, Machine::Never, 0, 2, {{0, 0, 100, p + 100}, {id, 0, 16384, nullptr}}, result, 5) == TooLate); }).join();
        assert(u.session->drop(id) == InUse && s.r.calls.left == 1);
        u.work(5, 10);
        // One slot is the listener's, one is owed; when the others are owed too there is no more, but the end still works.
        for (unsigned i = 0; i < 6; ++i) std::thread([&] { assert(u.call(Machine::module, Machine::Never, 0, 1, {{0, 0, 4, &v}}, result, 5) == TooLate); }).join();
        assert(u.call(Machine::module, Machine::Turn, 0, 0, {}, result, 5) == InUse && s.r.calls.left == 7);
        u.end();
        s.m.none(p, 16384);
        s.clean();
        assert(s.m.endedCount == 1);
        done("late answers");
    }
    // The program is closed while its threads wait: all of them come home. And a thread that is to end itself.
    {
        System s;
        for (unsigned round = 0; round < 6; ++round) {
            User u(s, 5, 500 + round);
            u.whole();
            std::vector<std::thread> t;
            std::atomic<unsigned> home{0};
            for (unsigned i = 0; i < 4; ++i) t.emplace_back([&, i] {
                int32_t result = 0;
                uint32_t v;
                Machine::ending = i == 3;
                const int rc = u.call(Machine::module, Machine::Never, 0, 1, {{0, 0, 4, &v}}, result, 1000000000);
                assert(rc == Closed);
                ++home;
            });
            s.wait([&] { return home == 1; });          // the one that is to end does not wait for the others
            std::this_thread::sleep_for(std::chrono::microseconds(300 * round));
            u.end();
            for (auto &x : t) x.join();
            assert(home == 4);
            int32_t result = 0;
            assert(!u.session->enter() && u.call(0, 0, 0, 0, {}, result) == Closed);
            u.end();
            s.clean();
        }
        assert(s.m.endedCount == 6);
        // Also the one that waits for the NPU's wishes.
        User u(s, 5, 599);
        int32_t result = -1;
        assert(!u.begin(result) && !result && !u.call(7, 5, 0, 0, {}, result) && !result);
        std::thread([&] {
            uint32_t last[4]{}, now[4]{};
            uint8_t wish[64];
            int32_t r = 0;
            Machine::ending = true;
            assert(u.call(7, 6, 2, 2, {{0, 0, 16, last}, {0, 0, 0, nullptr}, {0, 0, 16, now}, {0, 0, 64, wish}}, r) == Closed);
        }).join();
        u.end();
        s.clean();
        done("closing");
    }
    // The NPU refuses the program, or says nothing to it, or does not end it: nothing stays, and the next one works.
    for (const char *how : {"no program", "program silent", "endless"}) {
        System s(how);
        {
            User u(s, 6, 600);
            int32_t result = 0;
            const size_t held = Machine::taken;
            const int rc = u.begin(result, 6u << 20);
            assert(how[0] == 'n' ? !rc && uint32_t(result) == 0x80000403 && !u.session->program && Machine::taken - held < 1u << 20
                                 : how[0] == 'p' ? rc == TooLate && u.session->program : !rc && !result);
            u.end();
            s.clean();
            assert(s.m.endedCount == (how[0] == 'p') && (how[0] != 'e' || s.m.said.find("end=-804") != std::string::npos));
        }
        s.m.broken = "";
        if (how[0] == 'e') s.m.programs.at(600).ended = true;       // the NPU has noticed it in the end
        User u(s, 6, 601);
        u.whole();
        u.work(3, 5);
        u.end();
        s.clean();
        done(how);
    }
    // The NPU stops in the middle of everything.
    {
        System s;
        User u(s, 7, 700), other(s, 8, 800);
        u.whole();
        other.whole();
        int32_t result = 0;
        std::thread t([&] { int32_t r = 0; uint32_t v; assert(other.call(Machine::module, Machine::Never, 0, 1, {{0, 0, 4, &v}}, r, 1000000000) == Stopped); });
        assert(u.call(Machine::module, Machine::Burn, 0, 0, {}, result) == Stopped);
        t.join();
        assert(u.call(Machine::module, Machine::Turn, 0, 0, {}, result) == Stopped);
        u.end();
        other.end();
        s.wait([&] { return s.listener->step == Listener::Ended; });
        assert(s.listener->why == Stopped);
        s.clean();
        assert(!s.m.endedCount);
        done("the end of the NPU");
    }
    // No memory, at every place where some is wanted.
    {
        System s;
        unsigned failed = 0;
        for (size_t n = 0;; ++n) {
            // Of the large pieces only every so many.
            { Machine::Lock l(Machine::core); s.m.leaves = n; }
            Session x(s.r.calls);
            int rc = x.open(2, uint32_t(900 + n));
            if (!rc) {
                { Machine::Lock l(Machine::core); s.m.leaves += 19; }
                uint8_t *p = s.m.some(300001);
                memcpy(p, s.m.shell.data(), 300001);
                auto pages = s.m.of(p, (300001 + 4095) & ~4095);
                pages.whole = true;
                int32_t result = 0;
                rc = x.begin(pages, 300001, 8, 0, 0, "x", result);
                assert(rc == NoMemory || (!rc && !result));
            } else assert(rc == NoMemory);
            { Machine::Lock l(Machine::core); s.m.leaves = ~size_t(0); }
            x.end();
            s.clean();
            if (!rc) break;
            ++failed;
            if (n > 80 && n < 320) n += 30;
        }
        assert(failed > 80);
        done("no memory");
    }
    printf("PASS: %u cases\n", cases);
}
