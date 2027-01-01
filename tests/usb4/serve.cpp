// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2027 teyuu5757 and the Surface X2 Hackintosh contributors
// The disk behind a cable as the system has it (drivers/usb4/CableDisk.h), with several threads that read and write it at once, and what happens by
// itself with a plug (Cable.h). The cable goes at any moment: every request that was taken has one answer, its memory is given back, whoever asks
// afterwards is told that there is none, and the next plug finds everything in order.
#include <thread>
#include "../storage/DiskModel.h"
#define SURFACE_FAKE_IOKIT
#include "FakeIOKit.h"
#include "../../drivers/usb4/Cable.h"
// Its time is the real one as well, or the disk would seem to be silent for half a minute before anybody has looked whether the cable is there.
struct TunnelBoard : Machine { bool linked() const { return !cut; } void pause(unsigned n) { Machine::pause(n); if (n >= 20) std::this_thread::sleep_for(std::chrono::microseconds(n)); } void *operator new(size_t n) { return ::operator new(n, std::align_val_t(64)); } };
using TunnelReader = NvmeDisk<TunnelBoard>;
#include "../../drivers/usb4/CableDisk.h"

static CableServe serve;
struct Tally { std::atomic<unsigned> asked{0}, answered{0}, good{0}, refused{0}; };
struct One { Tally *all; std::atomic<int> *left; std::atomic<int> *errors; std::atomic<unsigned> times{0}; uint64_t bytes = 0; };
static void answer(void *target, void *, IOReturn status, UInt64 bytes)
{
    auto *o = static_cast<One *>(target);
    assert(o->times++ == 0 && (status || bytes == o->bytes));
    ++o->all->answered;
    if (status) ++*o->errors; else ++o->all->good;
    --*o->left;
}
// Writes something of its own to its own sectors, several requests at once, and reads it again.
static void client(SurfaceCableDisk *disk, unsigned who, Tally &t, std::atomic<bool> &stop)
{
    std::minstd_rand dice(who * 77 + 5);
    std::vector<uint8_t> out(1 << 20), in(1 << 20);
    while (!stop) {
        for (unsigned i = 0; i < out.size(); i += 4) { const uint32_t v = dice(); memcpy(&out[i], &v, 4); }
        const uint64_t base = 4096 + who * 100000ull + dice() % 1000 * 8;
        std::atomic<int> errors{0};
        for (const bool writes : {true, false}) {
            std::atomic<int> left{0};
            One one[8];
            IOReturn rc = 0;
            for (unsigned k = 0, at = 0; k < 8 && at < out.size(); ++k) {
                const unsigned n = k == 7 ? unsigned(out.size()) - at : 512u << dice() % 9;
                const unsigned bytes = n < out.size() - at ? n : unsigned(out.size()) - at;
                auto *m = new IOMemoryDescriptor((writes ? out : in).data() + at, bytes, writes ? kIODirectionOut : kIODirectionIn);
                one[k].all = &t; one[k].left = &left; one[k].errors = &errors; one[k].bytes = bytes;
                IOStorageCompletion c{&one[k], answer, nullptr};
                ++left;
                ++t.asked;
                if ((rc = disk->doAsyncReadWrite(m, base + at / 512, bytes / 512, nullptr, &c))) { assert(rc == kIOReturnNoDevice); --left; --t.asked; ++t.refused; ++errors; assert(m->held == 1 && !m->ready); }
                m->release();
                at += bytes;
            }
            while (left) std::this_thread::yield();
            if (errors) return;
            if (writes && dice() % 4 == 0 && disk->doSynchronize(0, 0, 0)) return;
        }
        assert(out == in);
    }
}

struct Plugs {
    enum : unsigned { Allowed = 1 };
    unsigned wantsPan = 0;
    bool in[2]{}, tunnel[2]{};
    std::vector<unsigned> renewed;
    bool there(unsigned i) const { return in[i]; }
    bool tunnels(unsigned i) const { return tunnel[i]; }
    bool renew(unsigned i) { renewed.push_back(i); return true; }
};
static void cable()
{
    using C = surface_usb4::Cable<Plugs>;
    Plugs p;
    C c(p);
    c.begin();
    uint64_t now = 1000000;
    assert(p.wantsPan == 1 && c.due(now) == -1);
    // A disk that is served and pulled; the same again; two at once, one after the other.
    for (unsigned i = 0; i < 2; ++i) {
        p.in[i] = p.tunnel[i] = true;
        assert(c.due(now) == int(i));
        p.in[i] = p.tunnel[i] = false;
        assert(!c.ended(i, C::Served, now) && c.due(now += 10) == -1);
        p.in[i] = p.tunnel[i] = true;
        assert(c.due(now += C::pause) == int(i));
        assert(!c.ended(i, C::Served, now) && c.due(now) == -1);                // let go of while it stays in: a moment later again
        assert(c.due(now += C::pause) == int(i));
        p.in[i] = p.tunnel[i] = false;
    }
    // One that does not work: three tries, before the last of them the connector is reset, and then nothing for as long as it is in. The other port is
    // served meanwhile.
    p.in[1] = p.tunnel[1] = true;
    assert(c.due(now) == 1 && !c.ended(1, C::Failed, now) && c.due(now) == -1 && p.renewed.empty());
    assert(c.due(now += C::pause) == 1 && !c.ended(1, C::Failed, now) && p.renewed == std::vector<unsigned>{1});
    p.in[1] = p.tunnel[1] = false;                                              // that is the reset, and no plug that was pulled
    for (unsigned t = 0; t < 30; ++t) assert(c.due(now += 100000) == -1);
    p.in[1] = p.tunnel[1] = true;
    assert(c.due(now += 100000) == 1 && c.ended(1, C::Failed, now) && p.renewed.size() == 1);
    for (unsigned t = 0; t < 300; ++t) assert(c.due(now += 100000) == -1);
    p.in[0] = p.tunnel[0] = true;
    assert(c.due(now) == 0 && !c.ended(0, C::Served, now));
    p.in[0] = p.tunnel[0] = false;
    p.in[1] = p.tunnel[1] = false;                                              // now it is pulled; a plug that only loses its touch for a moment is not
    assert(c.due(now += 1000) == -1 && c.due(now += 1400000) == -1);
    p.in[1] = p.tunnel[1] = true;
    assert(c.due(now += 1000) == -1 && c.due(now += 5000000) == -1);
    p.in[1] = p.tunnel[1] = false;
    assert(c.due(now += 1000) == -1 && c.due(now += 1600000) == -1);
    p.in[1] = p.tunnel[1] = true;
    assert(c.due(now += 1000) == 1 && !c.ended(1, C::Failed, now) && p.renewed.size() == 1);        // three tries again
    p.in[1] = p.tunnel[1] = false;
    for (unsigned t = 0; t < 30; ++t) assert(c.due(now += 100000) == -1);
    // One without a disk is left alone at once. One that is pulled in the middle is nobody's fault. One that comes back from the reset at USB 3 stays there.
    p.in[0] = p.tunnel[0] = true;
    assert(c.due(now) == 0 && c.ended(0, C::Nothing, now) && p.renewed.size() == 1);
    for (unsigned t = 0; t < 200; ++t) assert(c.due(now += 100000) == -1);
    p.in[0] = p.tunnel[0] = false;
    for (unsigned t = 0; t < 20; ++t) assert(c.due(now += 100000) == -1);
    p.in[0] = p.tunnel[0] = true;
    assert(c.due(now) == 0);
    p.tunnel[0] = false;
    for (unsigned t = 0; t < 5; ++t) assert(!c.ended(0, C::Failed, now));
    p.tunnel[0] = true;
    for (unsigned t = 0; t < 2; ++t) assert(c.due(now += C::pause) == 0 && !c.ended(0, C::Failed, now));
    p.tunnel[0] = false;
    for (unsigned t = 0; t < 300; ++t) assert(c.due(now += 100000) == -1);
    assert(p.renewed.size() == 2 && p.wantsPan == 1);
}

int main()
{
    cable();
    assert(serve.begin());
    IOService holder;
    std::minstd_rand dice(3);
    unsigned good = 0, refused = 0, cut = 0;
    constexpr unsigned plugs = 24;
    for (unsigned plug = 0; plug < plugs; ++plug) {
        // How it ends: the cable goes, somebody lets go of the disk, or the system ends (the last one).
        const unsigned how = plug + 1 == plugs ? 2 : plug % 4 == 3 ? 1 : 0;
        auto *m = new TunnelBoard;
        m->who = 0x300; m->topTag = 0xffbe;
        m->sectors = 7814037168;
        m->barAt = 0x41000000;
        m->card[0] = 0x577210ec; m->card[0x10] = 0x41000004;
        m->port[4] = 0x00100000;
        m->parf.clear(); m->clocks.clear();
        m->mine = {{"", 0, m->sectors - 1}};
        m->mineAre = 1;
        TunnelReader r(*m);
        assert(!r.visit(0x300, 0x577210ec, 0x41000000, false, true));
        m->lazy = true;
        std::atomic<SurfaceCableDisk *> shown{nullptr};
        std::atomic<bool> stop{false}, over{false};
        Tally t;
        std::thread system([&] {
            for (;;) { IOLockLock(serve.lock); const bool open = serve.open; IOLockUnlock(serve.lock); if (open && shown) break; std::this_thread::yield(); }
            std::vector<std::thread> all;
            for (unsigned i = 0; i < 4; ++i) all.emplace_back(client, shown.load(), i, std::ref(t), std::ref(stop));
            std::this_thread::sleep_for(std::chrono::microseconds(20000 + dice() % 60000));
            if (how == 0) m->cut = true;
            if (how == 1) over = true;
            if (how == 2) { stop = true; for (auto &a : all) a.join(); all.clear(); serve.end(); assert(!serve.held); }
            for (auto &a : all) a.join();
            // Whoever still holds the disk hears that it is gone.
            uint8_t some[512];
            auto *d = new IOMemoryDescriptor(some, 512, kIODirectionIn);
            while (serve.open) std::this_thread::yield();
            IOStorageCompletion none{};
            assert(!shown.load()->doEjectMedia());              // whatever else it said would be taken for a failure (IOBlockStorageDriver::ejectMedia())
            assert(shown.load()->doAsyncReadWrite(d, 0, 1, nullptr, &none) == kIOReturnNoDevice && shown.load()->doSynchronize(0, 0, 0) == kIOReturnNoDevice);
            d->release();
        });
        unsigned looks = 0;
        const auto end = serve.run(&holder, r, *m, [&] { ++looks; if (over.exchange(false)) serve.let(); return m->linked(); }, [] {}, [&](SurfaceCableDisk *d) { d->retain(); shown = d; });
        r.close();
        serve.held = false;
        system.join();
        assert(end == (how ? CableServe::System : CableServe::Gone));
        cut += how == 0 && t.asked - t.good > 2;                                // some were under way, and had to be answered
        if (how) assert(m->commands.back() == 0x100);                           // the last word to the disk: what was written stays
        assert(t.asked == t.answered && (how || t.good) && !serve.line.head && !serve.reader);
        assert(shown.load()->gone == 1 && shown.load()->shown == 1);
        shown.load()->release();
        assert(IOService::living == 1);
        if (how) assert(r.stopped == 1 && (m->flushes || !t.good));
        good += t.good;
        refused += t.refused;
        delete m;
    }
    assert(good > 1000 && refused && cut > 12);
    printf("usb4 serve: %u plugs, every request answered once, and what does not work is left alone until it is pulled\n", plugs);
}
