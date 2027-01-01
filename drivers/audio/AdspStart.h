// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// 27.3-0.1.9. Loading the audio processor (ADSP) of the Snapdragon X2 and starting it.
//
// The order is that of Linux's qcom_q6v5_pas.c, read as a specification, for a system without a hypervisor; the parts below it are Guoguang's
// (eaa3489, native-display: QcomMdt, QcomSmem, QcomSmp2p, QcomRpmh, BSD-2-Clause-Patent), unchanged. Different from his X1E, all from
// glymur.dtsi and measured on the Surface: other places of the doorbells and of the votes, no smaller audio system that the firmware has
// started before, and two images that are built for the very places reserved for them. The secure world checks Microsoft's signature.
#pragma once
#include "../../platform/PowerVote.h"
#include "../../platform/smmu/AppsStream.h"
extern "C" {
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/QcomMdt.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/QcomRpmh.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/QcomScm.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/QcomSmem.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/QcomSmp2p.h"
}

namespace surface8 {
// BOARD: the places as at(Place), get(Place, offset), set(Place, offset, value); memory(bytes) for good, physically in one piece, past the
// caches; call(service and command, kinds, a, b, c, d) to the secure world; tell(text) to the always-on processor; read(image, offset, to, n)
// and size(image) of the two files; work(), WORKBYTES of ordinary
// memory for a moment; pause(microseconds); say(format, ...). Its names of the places are those of diagnostics/lab/LabMap.h.
//
// WHICH: the numbers and names of the processor. The NPU's processor starts in the same way with its own (drivers/npu/NpuStart.h).
struct AdspNumbers {
    static constexpr uint32_t images[2] = {36, 1};              // of the secure world: the device tree, the firmware
    static constexpr uint16_t itemOut = 429, itemIn = 443, itemReason = 423, processor = 2;
    static constexpr unsigned doorbell = 3;                     // the doorbell's client
    static constexpr unsigned self = 0x1000, mask = 0;          // the stream of the processor itself
    // The rails that it needs until it votes for itself; the first STAY of them have other users too (RailVotes.h).
    static constexpr unsigned rails = 2, stay = 0;
    static const char *rail(unsigned i) { return i ? "lmx.lvl" : "lcx.lvl"; }
    static const char *way() { return "LP0"; }
    static const char *state(bool on) { return on ? "{class: image, res: load_state, name: adsp, val: on}" : "{class: image, res: load_state, name: adsp, val: off}"; }
    template<class Board> static constexpr typename Board::Place place(unsigned i) { return i ? Board::Adsp : Board::AdspDtb; }
};
template<class Board, class Which = AdspNumbers> struct AdspStart {
    enum Image : unsigned { DeviceTree, Main, Images };
    static constexpr const uint32_t (&numbers)[Images] = Which::images;
    static constexpr uint16_t itemOut = Which::itemOut, itemIn = Which::itemIn, itemReason = Which::itemReason, processor = Which::processor;
    static constexpr unsigned stateSignal = 2;                  // the doorbell's signal for the states
    enum State : uint32_t { Fatal = 1, Ready = 2, Handover = 4, StopAck = 8, ShutdownAck = 128 };

    Board &b;
    explicit AdspStart(Board &board) : b(board) {}

    struct Registers {
        Board &b;
        uint32_t get(unsigned at) const { return b.get(Board::Smmu, at); }
        void set(unsigned at, uint32_t v) const { b.set(Board::Smmu, at, v); }
        void pause(unsigned us) const { b.pause(us); }
        void barrier() const { __asm__ volatile("dsb sy" ::: "memory"); }
    } registers{b};
    using Stream = surface6::AppsStream<Registers>;

    QcomSmem smem{};
    QcomSmemPartition part{};
    QcomSmp2p states{};
    QcomMdtImage image[Images]{};
    typename Board::Memory header[Images]{}, tables{};
    bool loaded[Images]{}, voted = false, running = false;
    uint32_t value = 0;

    static constexpr typename Board::Place places[Images] = {Which::template place<Board>(0), Which::template place<Board>(1)};

    void ring(unsigned signal) { b.set(Board::Ipcc, 0xc, Which::doorbell << 16 | signal); }
    volatile uint8_t *item(uint16_t id, uint32_t *bytes = nullptr)
    {
        uint32_t at = 0, n = 0;
        if (qcom_smem_find(&smem, &part, id, &at, &n)) return nullptr;
        if (bytes) *bytes = n;
        return smem.base + at;
    }
    // The directory of the shared memory has a lock in hardware: whoever's number can be read back has it.
    int allocate(uint16_t id, uint32_t bytes)
    {
        // The lock knows only processors, and for it all of our drivers are the same one. Among themselves they take turns.
        b.alone(true);
        unsigned tries = 0;
        int rc = -100;
        for (b.set(Board::Mutex, 0, 1); b.get(Board::Mutex, 0) != 1 && ++tries < 1000; b.set(Board::Mutex, 0, 1)) b.pause(10);
        if (tries < 1000) {
            rc = qcom_smem_alloc(&smem, &part, id, bytes);
            b.set(Board::Mutex, 0, 0);
        }
        b.alone(false);
        return rc == QcomSmemExists ? 0 : rc;
    }
    // What the processor needs until it votes for itself: its rails, its way to the memory (the audio system's is the switch LP0; all it can give:
    // interconnect/qcom/glymur.c, and bcm-voter.c for the word), and the main clock. The other switches on that way serve the running system as
    // well and are on; a vote of ours for them, and its end, would replace the firmware's. For the same reason the clock's stays.
    bool vote(bool on)
    {
        constexpr unsigned dbBytes = 0x20000;
        uint8_t *copy = b.work();
        for (unsigned i = 0; i < dbBytes; i += 4) { const uint32_t w = b.get(Board::CmdDb, i); __builtin_memcpy(copy + i, &w, 4); }
        uint32_t address[Which::rails]{}, level[Which::rails]{};
        QcomRpmhResource rail[Which::rails]{};
        for (unsigned i = 0; i < Which::rails; ++i) {
            if (qcom_cmd_db_find(copy, dbBytes, Which::rail(i), &rail[i]) || qcom_rpmh_level_index(&rail[i], 0, &level[i])) return false;
            address[i] = rail[i].address;
        }
        QcomRpmhResource way{}, clock{};
        if (qcom_cmd_db_find(copy, dbBytes, Which::way(), &way) || qcom_cmd_db_find(copy, dbBytes, "xo.lvl", &clock)) return false;
        const uint32_t full = on ? 1u << 30 | 1u << 29 | 0x3fff : 1u << 30, ticks = 3;
        if (on && !request(&clock.address, &ticks, 1)) return false;
        return powerVote(b, address, level, Which::rails, [&](uint32_t *to) {
            using surface6::RailWishes;
            for (unsigned i = 0; i < Which::rails; ++i) {
                unsigned want = on ? RailWishes::most : 0;
                if (i < Which::stay) want = b.rails().ask(RailWishes::find(Which::rail(i)), RailWishes::Npu, want);
                (void)qcom_rpmh_level_index(&rail[i], want, &to[i]);
            }
        }) && request(&way.address, &full, 1);
    }
    bool request(const uint32_t *address, const uint32_t *data, unsigned count) { return powerVote(b, address, data, count); }
    struct Reader { Board *b; unsigned image; };
    static int read(void *context, uint64_t offset, void *to, size_t length)
    {
        auto *r = static_cast<Reader *>(context);
        return r->b->read(r->image, offset, to, length);
    }

    // The states of the two sides. Ours has to be there before the processor starts.
    int prepare()
    {
        smem = {b.at(Board::Smem), 0x200000};
        int rc = qcom_smem_partition(&smem, QCOM_SMEM_HOST_APPS, processor, &part);
        if (rc) { b.say("shared memory: %d\n", rc); return 1; }
        // What a processor that has been stopped left behind reads as "ready" (measured): its states, and how far the two queues of the link
        // (item 478, four words) had been read and written. It is off now, and begins with zeros itself.
        if (auto *old = reinterpret_cast<volatile uint32_t *>(item(itemIn))) for (unsigned i = 0; i < QCOM_SMP2P_MAX_ENTRIES; ++i) old[5 + 5 * i + 4] = 0;
        if (auto *queues = reinterpret_cast<volatile uint32_t *>(item(478))) for (unsigned i = 0; i < 4; ++i) queues[i] = 0;
        if ((rc = allocate(itemOut, QCOM_SMP2P_ITEM_BYTES))) { b.say("no place for our states: %d\n", rc); return 2; }
        qcom_smp2p_init_out(&states, reinterpret_cast<volatile uint32_t *>(item(itemOut)), 0, processor);
        (void)qcom_smp2p_add_entry(&states, "master-kernel");
        ring(stateSignal);
        for (unsigned i = 0; i < Images; ++i) {
            Reader r{&b, i};
            if ((rc = qcom_mdt_parse(&image[i], b.size(i), read, &r))) { b.say("image %u: %d\n", i, rc); return 3; }
            header[i] = b.memory(uint32_t(qcom_mdt_metadata_size(&image[i])));
            if (!header[i].data) return 6;
            // A copy first: the memory past the caches wants whole words.
            uint8_t *copy = b.work();
            const uint64_t n = qcom_mdt_metadata_size(&image[i]);
            if (n > Board::workBytes || qcom_mdt_metadata(&image[i], read, &r, copy, Board::workBytes)) return 4;
            put(header[i].data, copy, uint32_t(n));
        }
        const unsigned told = b.tell(Which::state(true));
        voted = vote(true);
        b.say("prepared: always-on processor %u, votes %u\n", told, voted);
        return told || !voted ? 5 : 0;
    }
    static void put(volatile uint8_t *to, const uint8_t *from, uint32_t n)
    {
        uint32_t i = 0;
        for (; i + 8 <= n; i += 8) { uint64_t w; __builtin_memcpy(&w, from + i, 8); *reinterpret_cast<volatile uint64_t *>(to + i) = w; }
        for (; i < n; ++i) to[i] = from[i];
        __asm__ volatile("dsb sy" ::: "memory");
    }
    int load(unsigned i)
    {
        const uint64_t base = b.address(places[i]), room = b.bytes(places[i]);
        auto r = b.call(QCOM_SCM_SVC_PIL << 8 | QCOM_SCM_PAS_INIT_IMAGE, qcom_scm_args(2, QCOM_SCM_VAL, QCOM_SCM_RW, 0), numbers[i], header[i].at);
        b.say("image %u: header x0=%lld x1=%llu\n", numbers[i], (long long)r.x0, (unsigned long long)r.x1);
        if (!r.fine()) return 1;
        loaded[i] = true;
        if (image[i].relocatable) {
            r = b.call(QCOM_SCM_SVC_PIL << 8 | QCOM_SCM_PAS_MEM_SETUP, qcom_scm_args(3, 0, 0, 0), numbers[i], base, qcom_mdt_span(&image[i]));
            b.say("image %u: place %#llx + %#llx x0=%lld x1=%llu\n", numbers[i], (unsigned long long)base, (unsigned long long)qcom_mdt_span(&image[i]),
                  (long long)r.x0, (unsigned long long)r.x1);
            if (!r.fine()) return 2;
        }
        uint8_t *piece = b.work();
        constexpr uint32_t whole = 65536;
        volatile uint8_t *to = b.at(places[i]);
        for (unsigned s = 0; s < image[i].count; ++s) {
            const auto &g = image[i].segment[s];
            uint64_t at = 0;
            if (!g.load) continue;
            if (qcom_mdt_place(&image[i], s, base, room, &at)) return 3;
            for (uint64_t done = 0; done < g.memory_size;) {
                const uint64_t left = g.memory_size - done, have = done < g.file_size ? g.file_size - done : 0;
                const uint32_t n = uint32_t(left < whole ? left : whole), take = uint32_t(have < n ? have : n);
                __builtin_memset(piece, 0, n);
                if (take && b.read(i, g.file_offset + done, piece, take)) return 4;
                put(to + at + done, piece, n);
                done += n;
            }
        }
        return 0;
    }
    // What the secure world lets this processor reach beside its own places: words of remoteproc.h's struct resource_table. How long the table
    // is stands in x3, also when the room for it (x2 = 20) was too small.
    unsigned wants(unsigned i, uint32_t *out, unsigned room)
    {
        for (uint32_t bytes = 16384;;) {
            auto in = b.memory(32768), to = b.memory(bytes);
            if (!in.data || !to.data) return 0;
            volatile uint64_t *more = reinterpret_cast<volatile uint64_t *>(in.data + 16384);       // IN itself: "the image has no table of its own"
            more[0] = to.at;
            more[1] = bytes;
            __asm__ volatile("dsb sy" ::: "memory");
            const uint32_t kinds = 5 | QCOM_SCM_VAL << 4 | QCOM_SCM_RO << 6 | QCOM_SCM_VAL << 8 | QCOM_SCM_RW << 10 | QCOM_SCM_VAL << 12;
            const auto r = b.call(QCOM_SCM_SVC_PIL << 8 | 0x21, kinds, numbers[i], in.at, 16, in.at + 16384);
            b.say("image %u: table x0=%lld x1=%llu x2=%llu x3=%llu\n", numbers[i], (long long)r.x0, (unsigned long long)r.x1, (unsigned long long)r.x2,
                  (unsigned long long)r.x3);
            if (r.x0 && r.x2 == 20 && r.x3 > bytes && r.x3 <= 1u << 20) { bytes = uint32_t(r.x3 + 4095) & ~4095u; continue; }
            if (r.x0 || r.x3 > 4 * uint64_t(room)) return 0;
            for (unsigned k = 0; k < r.x3 / 4; ++k) out[k] = reinterpret_cast<volatile uint32_t *>(to.data)[k];
            return unsigned(r.x3 / 4);
        }
    }
    // What the processor itself (the audio processor is stream 0x1000) may reach: its two images, and what WANTS has read, each place at its own address. As Linux does
    // it without a hypervisor (rproc_handle_devmem, qcom_pas_map_carveout), also in the kind of memory.
    static constexpr unsigned self = Which::self, tablePages = 96;
    int allow(Stream &s, const uint32_t *w, unsigned n)
    {
        unsigned why = 0, count = 0;
        for (unsigned i = 0; !why && i < Images; ++i) why = s.map(b.address(places[i]), b.address(places[i]), b.bytes(places[i]), Stream::Plain);
        if (n < 4 || w[0] != 1 || !w[1] || w[1] > n - 4) return 1;
        for (unsigned i = 0; !why && i < w[1]; ++i) {
            const uint32_t at = w[4 + i] / 4;
            if (w[4 + i] % 4 || at > n - 6 || w[at] > 1 || w[at + 1] != w[at + 2]) return 2;
            if ((why = s.map(w[at + 1], w[at + 2], w[at + 3], Stream::Plain, w[at + 4] & 2))) b.say("place %#x + %#x: %u\n", w[at + 1], w[at + 3], why);
            ++count;
        }
        b.alone(true);
        if (!why) why = s.open();
        if (!why) why = s.route(self, Which::mask);
        b.alone(false);
        b.say("stream %#x: %u places, %u of %u pages, bank %u, number %u: %u\n", self, count, s.used, s.pages, s.bank, s.tag, why);
        return why ? 3 : 0;
    }
    int go(unsigned i)
    {
        const auto r = b.call(QCOM_SCM_SVC_PIL << 8 | QCOM_SCM_PAS_AUTH_AND_RESET, qcom_scm_args(1, 0, 0, 0), numbers[i]);
        b.say("image %u: start x0=%lld x1=%llu\n", numbers[i], (long long)r.x0, (unsigned long long)r.x1);
        return !r.fine();
    }
    // Once for every ring of its doorbell, or now and then.
    uint32_t look(uint32_t *changed = nullptr)
    {
        uint32_t c = 0;
        if (!states.in) states.in = reinterpret_cast<volatile uint32_t *>(item(itemIn));
        if (states.in && qcom_smp2p_service(&states, "slave-kernel", &value, &c)) ring(stateSignal);
        if (changed) *changed = c;
        return value;
    }
    // Why it stopped, in its own words.
    void reason(char *to, unsigned room)
    {
        QcomSmemPartition all{};
        uint32_t at = 0, n = 0, i = 0;
        if (!qcom_smem_partition(&smem, QCOM_SMEM_HOST_GLOBAL, QCOM_SMEM_HOST_GLOBAL, &all) && !qcom_smem_find(&smem, &all, itemReason, &at, &n))
            for (; i + 1 < room && i < n && smem.base[at + i]; ++i) to[i] = smem.base[at + i] >= 32 && smem.base[at + i] < 127 ? char(smem.base[at + i]) : '.';
        to[i] = 0;
    }
    // Only when it has not begun to talk, or has said that it is ready to go (AdspLink::leave). Measured: a processor with an open link that is
    // simply stopped takes the whole machine with it, a few seconds later.
    void stop()
    {
        for (unsigned i = Images; i-- > 0;) if (loaded[i]) {
            const auto r = b.call(QCOM_SCM_SVC_PIL << 8 | QCOM_SCM_PAS_SHUTDOWN, qcom_scm_args(1, 0, 0, 0), numbers[i]);
            b.say("image %u: stop x0=%lld x1=%llu\n", numbers[i], (long long)r.x0, (unsigned long long)r.x1);
            loaded[i] = !r.fine();
        }
        if (voted) voted = !vote(false);
        (void)b.tell(Which::state(false));
    }
};
} // namespace surface8
