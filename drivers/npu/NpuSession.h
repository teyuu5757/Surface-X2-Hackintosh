// SPDX-License-Identifier: BSD-2-Clause-Patent
// A program's session with the NPU: a space of addresses of its own, the memory that it has lent to the NPU, its program there, and its calls.
//
// Upstream's (Guoguang, eb4b443, X1ECdspService.cpp and X1ECdspSmmu.h; BSD-2-Clause-Patent) without IOKit, which is in NpuDoor.h. The addresses and
// the tables are his X1ECdspCore, unchanged. The X2's own: three kinds of streams for a session, and its number from bit 56 on in an address
// ("qcom,kaanapali-fastrpc"; glymur.dtsi and fastrpc.c, read as specifications).
//
// Whatever a program or the NPU does wrong stays in the session: the NPU finds the pages of the session and no others, and no page goes back to
// the system before the NPU's program has ended or its way to the memory is closed.
#pragma once
#include "NpuCalls.h"
#include "../../platform/smmu/AppsStream.h"

namespace surface12 {
// BOARD, beside what NpuCalls.h wants: grab(bytes) and drop(piece) for memory in one piece below 64 GiB, with zeros, of the type Held {data, at,
// bytes}; and the type Pages of memory in many, of which pages(bytes, seen) gives the kernel's own: valid(), bytes, at(offset, run) the place and how
// far it goes on, sync(offset, bytes), data if the kernel sees it, fixed if nobody may write to it, drop().
template<class Board> struct NpuSpace {
    struct Registers {
        Board &b;
        uint32_t get(unsigned at) const { return b.get(Board::Smmu, at); }
        void set(unsigned at, uint32_t v) const { b.set(Board::Smmu, at, v); }
        void pause(unsigned us) const { b.pause(us); }
        void barrier() const { __asm__ volatile("dsb sy" ::: "memory"); }
    };
    using Stream = surface6::AppsStream<Registers>;
    static constexpr uint32_t page = 4096, first = 0x10000000, room = 0xc0000000, piece = 16384;
    static constexpr unsigned numberAt = 56, pieces = 512;      // of tables; those for 3 GiB in single pages are 1539

    Board &b;
    Registers registers{b};
    Stream way{registers, nullptr, 0, 1};
    X1ECdspIovaAlloc addresses{};
    X1ECdspPt table{};
    uint64_t *lastData[4][512]{};
    uint64_t lastAt[4][512]{};
    typename Board::Held held[pieces]{};
    unsigned count = 0, given = piece / page, number = 0;
    explicit NpuSpace(Board &board) : b(board) {}

    static bool there(unsigned n) { return (n >= 1 && n <= 8) || (n >= 12 && n <= 14); }      // 9 is the secure world's
    int open(unsigned n)
    {
        if (!there(n) || number) return Bad;
        x1e_cdsp_iova_init(&addresses, first, room);
        for (unsigned i = 0; i < 4; ++i) { table.l3_va[i] = lastData[i]; table.l3_pa[i] = lastAt[i]; }
        table.ops = {this, [](void *self, uint64_t **data, uint64_t *at) { return static_cast<NpuSpace *>(self)->fresh(data, at); },
                     [](void *self, const void *data, size_t bytes) { static_cast<NpuSpace *>(self)->b.sync(data, bytes); }};
        if (fresh(&table.l1_va, &table.l1_pa)) { free(); return NoMemory; }
        way.tables = table.l1_va;
        way.at = table.l1_pa;
        b.alone(true);
        unsigned why = way.open();
        if (!why) why = way.route(0x2400 | n, 0x440);
        if (!why) why = way.route(0x1960 | n, 0);
        if (!why) why = way.route(0x19c0 | n, 0);
        if (why) way.close();
        b.alone(false);
        if (why) { b.say("npu session=%u way=%u\n", n, why); free(); return NoWay; }
        number = n;
        return Fine;
    }
    // PAGES, from their beginning, BYTES long: AT is where the NPU finds them, with the session's number.
    template<class Pages> int put(Pages &p, uint64_t bytes, uint64_t &at)
    {
        if (!number || !bytes || bytes % page || bytes > 1u << 30) return Bad;
        uint32_t a = x1e_cdsp_iova_alloc(&addresses, uint32_t(bytes), bytes >= 0x200000 ? 0x200000 : page);
        if (!a) a = x1e_cdsp_iova_alloc(&addresses, uint32_t(bytes), page);
        if (!a) return NoMemory;
        for (uint64_t o = 0; o < bytes;) {
            uint64_t run = 0;
            const uint64_t from = p.at(o, run);
            run = (run < bytes - o ? run : bytes - o) & ~uint64_t(page - 1);
            if (!from || from % page || !run || (from + run - 1) >> 36 || x1e_cdsp_pt_map_contig_run(&table, a + uint32_t(o), from, run)) {
                clear(a, bytes);
                return NoMemory;
            }
            o += run;
        }
        if (p.fixed) guard(a, bytes);
        if (!forget()) { clear(a, bytes); return NoWay; }
        at = uint64_t(number) << numberAt | a;
        return Fine;
    }
    void take(uint64_t at, uint64_t bytes) { clear(uint32_t(at), bytes); }
    // The NPU has no way to the memory any more.
    void close()
    {
        if (!number) return;
        b.alone(true);
        way.close();
        b.alone(false);
        number = 0;
        free();
    }
    uint32_t fault(uint64_t &far) const { return number ? way.fault(far) : 0; }

private:
    // Not to be written by the NPU either.
    void guard(uint32_t a, uint64_t bytes)
    {
        for (uint64_t o = 0; o < bytes;) {
            const uint32_t x = a + uint32_t(o);
            uint64_t *e = &table.l2_va[x >> 30][x >> 21 & 511];
            const bool block = (*e & 3) == 1;
            if (!block) e = &table.l3_va[x >> 30][x >> 21 & 511][x >> 12 & 511];
            *e |= 0x80;
            b.sync(e, sizeof(*e));
            o += block ? 0x200000 : page;
        }
    }
    void clear(uint32_t a, uint64_t bytes)
    {
        (void)x1e_cdsp_pt_unmap_range(&table, a, bytes);
        (void)forget();
        x1e_cdsp_iova_free(&addresses, a);
    }
    // What the SMMU remembers of this space.
    bool forget()
    {
        if (!way.bank) return true;
        const unsigned at = way.base();
        registers.barrier();
        registers.set(at + 0x618, 0);
        registers.set(at + 0x7f0, 0);
        for (unsigned i = 0; i < 100000; ++i) { if (!(registers.get(at + 0x7f4) & 1)) return true; b.spin(1); }
        return false;
    }
    int fresh(uint64_t **data, uint64_t *at)
    {
        if (given == piece / page) {
            if (count == pieces || !(held[count] = b.grab(piece)).data) return -12;
            ++count;
            given = 0;
        }
        const auto &h = held[count - 1];
        *data = reinterpret_cast<uint64_t *>(h.data + given * page);
        *at = h.at + given * page;
        ++given;
        return 0;
    }
    void free()
    {
        while (count) b.drop(held[--count]);
        given = piece / page;
        __builtin_memset(&table, 0, sizeof(table));
        __builtin_memset(lastData, 0, sizeof(lastData));
        __builtin_memset(lastAt, 0, sizeof(lastAt));
    }
};

template<class Board> struct NpuSession {
    using Calls = NpuCalls<Board>;
    using Pages = typename Board::Pages;
    static constexpr unsigned slots = 8, slotBytes = 128 * 1024, buffers = 512, arguments = X1E_CDSP_MAX_ARGS, inside = 120 * 1024;
    static constexpr uint32_t unsignedModule = 1u << 3;
    // Of a buffer: the NPU only reads it, and it is written once; or only the NPU touches it; or others than the processor write it past its caches.
    enum Kind : uint32_t { ReadOnly = 1u << 1, NpuOnly = 1u << 2, Foreign = 1u << 3 };
    struct Buffer { uint32_t id, kind; uint64_t at, bytes; Pages pages; unsigned users; bool clean; };
    struct Argument { uint32_t buffer; uint64_t offset, bytes; void *data; };       // BUFFER 0: DATA, in the kernel's memory

    Calls &calls;
    Board &b;
    typename Board::Gate gate;
    NpuSpace<Board> space;
    Pages control{}, shell{}, start{};
    uint64_t controlAt = 0;
    NpuSlot slot[slots + 1]{};           // the last one is for the end
    Buffer buffer[buffers]{};
    uint32_t next = 1, client = 0;
    uint64_t mapped = 0;
    unsigned within = 0;            // threads in here
    bool program = false, closing = false, coherent = true;         // COHERENT: the NPU sees the processor's caches (glymur.dtsi: dma-coherent)
    explicit NpuSession(Calls &c) : calls(c), b(c.b), space(c.b) {}

    // N: the number of the session. WHO: a number for its program on the NPU, never used twice.
    int open(unsigned n, uint32_t who)
    {
        int rc = space.open(n);
        if (rc) return rc;
        control = b.pages((slots + 1) * slotBytes, true);
        if (!control.valid()) rc = NoMemory;
        if (!rc) rc = space.put(control, (slots + 1) * slotBytes, controlAt);
        if (rc) { space.close(); control.drop(); return rc; }
        for (unsigned i = 0; i <= slots; ++i) { slot[i].data = control.data + i * slotBytes; slot[i].at = controlAt + i * slotBytes; slot[i].bytes = slotBytes; }
        client = who;
        return Fine;
    }
    // Every way in from outside passes here, so that end() knows when nobody is inside any more.
    bool enter()
    {
        gate.lock();
        const bool fine = !closing && client;
        within += fine;
        gate.unlock();
        return fine;
    }
    void leave() { gate.lock(); if (!--within) gate.wake(&within); gate.unlock(); }

    // A program for the NPU: SHELL, of WHOLE bytes, is Qualcomm's fastrpc_shell_unsigned_3, which then loads what it is told to. The session keeps it.
    int begin(Pages &from, uint32_t whole, uint32_t attributes, uint32_t signature, uint64_t memory, const char *name, int32_t &result)
    {
        const uint64_t shellBytes = (uint64_t(whole) + 4095) & ~4095ull;
        if (!whole || shellBytes > from.bytes || whole > 8u << 20) { from.drop(); return Bad; }
        gate.lock();
        const bool twice = program || shell.valid() || start.valid();
        if (!twice) { shell = from; from = {}; }
        gate.unlock();
        if (twice) { from.drop(); return InUse; }
        // At least four times the shell's size, whole MiB (fastrpc_init_create_process).
        const uint64_t least = uint64_t(whole) * 4 > 4u << 20 ? uint64_t(whole) * 4 : 4u << 20;
        memory = memory < least ? least : memory > 32u << 20 ? 32u << 20 : memory;
        memory = (memory + 0xfffff) & ~0xfffffull;
        uint64_t shellAt = 0, startAt = 0;
        int rc = shell.sync(0, shellBytes) ? int(Fine) : int(NoMemory);
        if (!rc && !(start = b.pages(memory, false)).valid()) rc = NoMemory;
        if (!rc && !start.sync(0, memory)) rc = NoMemory;
        gate.lock();
        if (!rc) rc = space.put(shell, shellBytes, shellAt);
        if (!rc && (rc = space.put(start, memory, startAt))) space.take(shellAt, shellBytes);
        gate.unlock();
        if (!rc) {
            struct { uint32_t client, name, file, pages, attributes, signature; } head = {client, 0, whole, 1, attributes, signature};
            struct { uint64_t at, bytes; } pages = {startAt, memory};
            char own[32]{};
            for (unsigned i = 0; i < 31 && name[i]; ++i) own[i] = name[i];
            while (own[head.name++]) {}                 // with its zero
            NpuSlot *s = pick();
            if (!s) rc = InUse;
            else {
                s->args[0] = {&head, sizeof(head), 0, 0, 0, 0, 0};
                s->args[1] = {own, head.name, 0, 0, 0, 0, 0};
                s->args[2] = {nullptr, whole, shellAt, shellBytes, 0, 0, 1};
                s->args[3] = {&pages, sizeof(pages), 0, 0, 0, 0, 0};
                rc = calls.make(*s, {0, X1E_CDSP_HANDLE_INIT, x1e_cdsp_scalars(0, X1E_CDSP_RMID_INIT_CREATE_ATTR, 4, 0, 0, 0), Calls::User, client, int32_t(0x20000000 | client)}, 10000, false, false, result);
            }
            // One that has not answered may still come to be: it is ended with the session, and its memory stays until then.
            if (rc == TooLate || rc == Closed || (!rc && !result)) program = true;
            else { gate.lock(); space.take(startAt, memory); space.take(shellAt, shellBytes); gate.unlock(); }
        }
        if (!program) {
            Pages a, c;
            gate.lock(); a = shell; c = start; shell = {}; start = {}; gate.unlock();
            a.drop();
            c.drop();
        }
        return rc;
    }

    // Lends PAGES to the NPU. The session keeps them until drop() or its end.
    int lend(Pages &pages, uint64_t bytes, uint32_t kind, uint32_t &id, uint64_t &at)
    {
        if (pages.fixed) kind |= ReadOnly;
        if ((kind & ~(ReadOnly | NpuOnly | Foreign)) || (kind & (ReadOnly | NpuOnly)) == (ReadOnly | NpuOnly) || (kind & Foreign && kind != Foreign) || !bytes || bytes > pages.bytes) { pages.drop(); return Bad; }
        gate.lock();
        Buffer *f = nullptr;
        for (auto &x : buffer) if (!x.id) { f = &x; break; }
        int rc = f ? space.put(pages, bytes, at) : int(Full);
        if (!rc) {
            if (!++next) next = 1;
            *f = {next, kind, at, bytes, pages, 0, false};
            id = next;
            mapped += bytes;
        }
        gate.unlock();
        if (rc) pages.drop();
        return rc;
    }
    int drop(uint32_t id)
    {
        Pages pages{};
        gate.lock();
        Buffer *f = find(id);
        const int rc = !f ? int(Bad) : f->users ? int(InUse) : int(Fine);
        if (!rc) { space.take(f->at, f->bytes); mapped -= f->bytes; pages = f->pages; *f = {}; }
        gate.unlock();
        if (!rc) pages.drop();
        return rc;
    }

    // A call of a function in the session's program. KINDS as in Qualcomm's remote.h: pieces in, pieces out, handles in and out. LIMIT in
    // milliseconds; the question of a program's own thread for the next wish of the NPU waits for as long as it takes.
    int call(uint32_t handle, uint32_t kinds, const Argument *a, unsigned limit, int32_t &result)
    {
        const unsigned in = x1e_cdsp_sc_inbufs(kinds), pieces = in + x1e_cdsp_sc_outbufs(kinds), all = x1e_cdsp_sc_total(kinds), method = kinds >> 24 & 31;
        // Programs are made and ended here only.
        if (handle == X1E_CDSP_HANDLE_INIT) return NotAllowed;
        if (!program) return NoWay;
        if (all > arguments) return Bad;
        NpuSlot *s = pick();
        if (!s) return InUse;
        uint32_t used[arguments]{};
        bool by[arguments]{};           // whose caches are to be seen to by hand
        int rc = Fine;
        gate.lock();
        for (unsigned i = 0; i < all && !rc; ++i) {
            if (!a[i].buffer) {
                if (i >= pieces && a[i].bytes) rc = Bad; else s->args[i] = {a[i].data, a[i].bytes, 0, 0, 0, 0, 0};
                continue;
            }
            Buffer *f = find(a[i].buffer);
            if (!f || a[i].offset > f->bytes || a[i].bytes > f->bytes - a[i].offset || (f->kind & ReadOnly && i >= in && i < pieces)) { rc = Bad; break; }
            // A piece is told by the pages that it touches (fastrpc_get_args), a handle by the whole buffer.
            const uint64_t skip = i < pieces ? a[i].offset & ~4095ull : 0, touched = (a[i].offset - skip + a[i].bytes + 4095) & ~4095ull;
            s->args[i] = {nullptr, a[i].bytes, f->at + skip, i < pieces ? touched : f->bytes, int32_t(f->id), a[i].offset - skip, 1};
            ++f->users;
            used[i] = f->id;
            by[i] = i < pieces && a[i].bytes && (!coherent || f->kind & Foreign);
        }
        gate.unlock();
        for (unsigned i = 0; i < pieces && !rc; ++i) if (by[i]) rc = out(used[i], a[i].offset, a[i].bytes);
        __asm__ volatile("dsb ish" ::: "memory");
        const bool wish = (handle == X1E_CDSP_HANDLE_LISTENER && method == 4) || (handle == 7 && method == 6);
        if (rc) s->give();
        else rc = calls.make(*s, {client, handle, kinds, Calls::User, client}, limit, wish, false, result);
        for (unsigned i = in; i < pieces && !rc; ++i) if (by[i]) rc = back(used[i], a[i].offset, a[i].bytes);
        // The NPU may still write to the buffers of a call that nobody waits for any more: they stay until the program ends.
        if (rc != TooLate && rc != Closed) {
            gate.lock();
            for (unsigned i = 0; i < all; ++i) if (used[i]) if (Buffer *f = find(used[i])) --f->users;
            gate.unlock();
        }
        return rc;
    }

    // Once, whatever has happened. Afterwards nothing of the session is left, here or on the NPU.
    void end()
    {
        gate.lock();
        const bool once = !closing;
        closing = true;
        gate.unlock();
        if (!once || !client) return;
        // Those who are on their way in come to their call only now: so more than once.
        gate.lock();
        while (within) { gate.unlock(); calls.cut(client); gate.lock(); if (within) (void)gate.wait(&within, 5000, true); }
        gate.unlock();
        if (program && !calls.broken) {
            int32_t result = 0, who = int32_t(client);
            NpuSlot &s = slot[slots];
            s.busy = true;
            s.args[0] = {&who, sizeof(who), 0, 0, 0, 0, 0};
            const int rc = calls.make(s, {0, X1E_CDSP_HANDLE_INIT, x1e_cdsp_scalars(0, X1E_CDSP_RMID_INIT_RELEASE, 1, 0, 0, 0), Calls::User, ~client, int32_t(0x40000000 | client)}, 5000, false, true, result);
            if (rc || result) b.say("npu session=%u end=%d result=%x\n", space.number, rc, unsigned(result));
        }
        // What the SMMU has not let through, for the journal.
        uint64_t far = 0;
        if (const uint32_t refused = space.fault(far)) b.say("npu session=%u refused=%x at=%llx syndrome=%x\n", space.number, refused, (unsigned long long)far, b.get(Board::Smmu, space.way.base() + 0x68));
        // From here on nothing of it can be reached, even if the program has not ended.
        space.close();
        calls.forget(client);
        calls.forget(~client);
        for (auto &f : buffer) if (f.id) { f.pages.drop(); f = {}; }
        shell.drop();
        start.drop();
        control.drop();
        program = false;
        mapped = 0;
    }

private:
    Buffer *find(uint32_t id) { if (id) for (auto &f : buffer) if (f.id == id) return &f; return nullptr; }
    // One of the eight; all of them are taken only for moments, or by calls that the NPU still owes.
    NpuSlot *pick()
    {
        for (unsigned i = 0; i < 2000; ++i) {
            for (unsigned k = 0; k < slots; ++k) if (slot[k].data && slot[k].take()) return &slot[k];
            b.pause(1000);
        }
        return nullptr;
    }
    // Before a call. A buffer that only one side writes needs it once, but then as a whole.
    int out(uint32_t id, uint64_t offset, uint64_t bytes)
    {
        gate.lock();
        Buffer *f = find(id);
        const bool once = f->kind & (ReadOnly | NpuOnly), done = f->clean;
        Pages pages = f->pages;                         // stays, for the buffer has a user
        const uint64_t all = f->bytes;
        gate.unlock();
        if (once && done) return Fine;
        if (!(once ? pages.sync(0, all) : pages.sync(offset, bytes))) return NoMemory;
        if (once) { gate.lock(); f->clean = true; gate.unlock(); }
        return Fine;
    }
    int back(uint32_t id, uint64_t offset, uint64_t bytes)
    {
        gate.lock();
        Buffer *f = find(id);
        const bool never = f->kind & NpuOnly;
        Pages pages = f->pages;
        gate.unlock();
        return never || pages.sync(offset, bytes) ? int(Fine) : int(NoMemory);
    }
};
} // namespace surface12
