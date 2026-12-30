// SPDX-License-Identifier: BSD-2-Clause-Patent
// 27.3-0.3.1. What the video unit of the Snapdragon X2 may reach, its firmware, and its first answer.
//
// The order is that of Linux's iris driver for a machine without a hypervisor (iris_firmware.c with the patch "Enable Secure PAS support with
// IOMMU managed by Linux", iris_vpu_common.c), read as a specification; how an image is taken apart and given to the secure world is
// Guoguang's (QcomMdt, BSD-2-Clause-Patent) and as in drivers/audio/AdspStart.h. The secure world checks the signature.
//
// Three tables. The firmware's own accesses (stream 0x19e2) see its 12 MiB at address 0 and nothing else. The streams of the data have one (0x1940,
// 0x1944, 0x19e0) and pictures another (0x1943), as Linux has it since November 2026 (glymur.dtsi); in both only the memory of this driver's buffers is
// found, above 0x25800000: what is below belongs to protected video, by the parts that the secure world is told.
#pragma once
#include "../../platform/smmu/AppsStream.h"
extern "C" {
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/QcomMdt.h"
#include "../../third_party/snapdragon-hackintosh/stage1-kc/native-display/QcomScm.h"
}

namespace surface9 {
// Pages of 4 KiB, three levels, 36 bits, in the form of AppsStream.h, whose first page is the root here too. Unlike there an entry may be replaced:
// a session's buffers take the places of the last one's. Between them the caller has the SMMU forget what it knew (forget()).
template<class IO> struct VideoTable {
    using Stream = surface6::AppsStream<IO>;
    static constexpr uint32_t page = 4096, first = 0x25800000, end = 0xe0000000;
    IO &io;
    volatile uint64_t *tables;
    uint64_t at;
    unsigned pages, used = 1;
    Stream stream;
    // Where the last entry was: the next one is nearly always in the same 2 MiB. The way there is four reads past the caches, and a film in 4K has
    // some 50000 pages: to take them out took 75 ms (27.3-0.5.4, measured). A table once made stays where it is.
    uint32_t near = ~0u;
    volatile uint64_t *leaf = nullptr;

    VideoTable(IO &board, volatile uint64_t *memory, uint64_t where, unsigned count)
        : io(board), tables(memory), at(where), pages(count), stream(board, memory, where, 1) {}
    // For the processor and the unit alike, through the caches.
    bool put(uint32_t from, uint64_t to, bool present = true)
    {
        if (from % page || to % page || from < first || from >= end || to >> 40) return false;
        if (from >> 21 != near) {
            volatile uint64_t *last = next(tables + (from >> 30));
            if (last) last = next(last + (from >> 21 & 511));
            if (!last) return false;
            leaf = last;
            near = from >> 21;
        }
        leaf[from >> 12 & 511] = present ? to | 0xc00 | 0x40 | 3u << 8 | Stream::Cached << 2 | 3 : 0;
        return true;
    }
    bool forget()
    {
        io.barrier();
        const unsigned b = stream.base();
        if (!stream.bank) return true;
        io.set(b + 0x618, 0);
        io.set(b + 0x7f0, 0);
        // It has forgotten within some microseconds, and even the shortest pause puts the thread to sleep: at first it only looks.
        for (unsigned i = 0; i < 1064; ++i) { if (!(io.get(b + 0x7f4) & 1)) return true; if (i >= 64) io.pause(1); }
        return false;
    }
private:
    volatile uint64_t *next(volatile uint64_t *entry)
    {
        if (!*entry) {
            if (used == pages) return nullptr;
            const uint64_t fresh = at + uint64_t(page) * used++;
            *entry = fresh | 3;
        }
        return tables + ((*entry & 0xfffffff000ULL) - at) / 8;
    }
};

template<class Board> struct VideoStart {
    static constexpr unsigned number = 9, firmwareStream = 0x19e2, streams[] = {0x1940, 0x1944, 0x19e0}, pictureStream = 0x1943;
    static constexpr unsigned firmwarePages = 8, dataPages = 1500;      // of tables: the second is enough for all of 0x25800000 to 0xe0000000, twice
    enum Why : unsigned { Fine, Image, Memory, Known, Header, Place, Room, File, FirmwareStream, Start, Region, Silent, DataStream };

    struct Registers {
        Board &b;
        uint32_t get(unsigned at) const { return b.get(Board::Smmu, at); }
        void set(unsigned at, uint32_t v) const { b.set(Board::Smmu, at, v); }
        void pause(unsigned us) const { b.pause(us); }
        void barrier() const { __asm__ volatile("dsb sy" ::: "memory"); }
    };
    using Stream = surface6::AppsStream<Registers>;
    using Table = VideoTable<Registers>;

    Board &b;
    Registers registers;
    typename Board::Memory header{}, own{};
    QcomMdtImage image{};               // 4 KiB, which is too much for a kernel thread's stack
    alignas(Stream) unsigned char ownPlace[sizeof(Stream)];
    alignas(Table) unsigned char dataPlace[sizeof(Table)], picturePlace[sizeof(Table)];
    Stream *firmware = nullptr;
    Table *table = nullptr, *pictures = nullptr;
    bool loaded = false, open = false;
    uint32_t status = 0;
    explicit VideoStart(Board &board) : b(board), registers{board} {}

    struct Reader { Board *b; };
    static int read(void *context, uint64_t offset, void *to, size_t length) { return static_cast<Reader *>(context)->b->read(offset, to, length); }
    static void put(volatile uint8_t *to, const uint8_t *from, uint32_t n)
    {
        uint32_t i = 0;
        for (; i + 8 <= n; i += 8) { uint64_t w; __builtin_memcpy(&w, from + i, 8); *reinterpret_cast<volatile uint64_t *>(to + i) = w; }
        for (; i < n; ++i) to[i] = from[i];
        __asm__ volatile("dsb sy" ::: "memory");
    }

    // The table of the data, before the unit runs. Once.
    unsigned reach()
    {
        if (table && pictures && open) return Fine;
        Table **const both[] = {&table, &pictures};
        for (Table **t : both) if (!*t) {
            const bool first = t == &table;
            const auto m = b.memory(dataPages * 4096);
            if (!m.data) return Memory;
            *t = new (static_cast<void *>(first ? dataPlace : picturePlace)) Table(registers, reinterpret_cast<volatile uint64_t *>(m.data), m.at, dataPages);
        }
        b.alone(true);
        unsigned why = table->stream.open();
        for (const unsigned s : streams) if (!why) why = table->stream.route(s, 0);
        if (!why) why = pictures->stream.open();
        if (!why) why = pictures->stream.route(pictureStream, 0);
        if (why) { table->stream.close(); pictures->stream.close(); }
        b.alone(false);
        b.say("video streams: bank %u, number %u; pictures: bank %u, number %u: %u\n", table->stream.bank, table->stream.tag, pictures->stream.bank, pictures->stream.tag, why);
        open = !why;
        return why ? DataStream : Fine;
    }
    // The firmware's place is ours only until the firmware is started (go), and again after it was stopped.
    unsigned load()
    {
        if (!b.show(Board::VideoRam)) return Memory;
        const unsigned why = bring();
        b.hide(Board::VideoRam);
        return why;
    }
    // iris_load_fw_to_memory and iris_fw_load.
    unsigned bring()
    {
        Reader r{&b};
        int rc = qcom_mdt_parse(&image, b.size(), read, &r);
        if (rc) { b.say("video firmware: %d\n", rc); return Image; }
        const uint64_t n = qcom_mdt_metadata_size(&image), base = b.address(Board::VideoRam), room = b.bytes(Board::VideoRam);
        if (!header.data) header = b.memory(uint32_t(n));
        if (!own.data) own = b.memory(firmwarePages * 4096);
        if (!header.data || !own.data || n > header.bytes || n > Board::workBytes) return Memory;
        if (qcom_mdt_metadata(&image, read, &r, b.work(), Board::workBytes)) return File;
        put(header.data, b.work(), uint32_t(n));
        auto a = b.call(QCOM_SCM_SVC_PIL << 8 | QCOM_SCM_PAS_IS_SUPPORTED, qcom_scm_args(1, 0, 0, 0), number);
        if (a.x0 || !a.x1) { b.say("video firmware: not known to the secure world, x0=%lld x1=%llu\n", (long long)a.x0, (unsigned long long)a.x1); return Known; }
        a = b.call(QCOM_SCM_SVC_PIL << 8 | QCOM_SCM_PAS_INIT_IMAGE, qcom_scm_args(2, QCOM_SCM_VAL, QCOM_SCM_RW, 0), number, header.at);
        b.say("video firmware: header x0=%lld x1=%llu\n", (long long)a.x0, (unsigned long long)a.x1);
        if (!a.fine()) return Header;
        loaded = true;
        if (image.relocatable) {
            a = b.call(QCOM_SCM_SVC_PIL << 8 | QCOM_SCM_PAS_MEM_SETUP, qcom_scm_args(3, 0, 0, 0), number, base, qcom_mdt_span(&image));
            b.say("video firmware: place %#llx + %#llx x0=%lld x1=%llu\n", (unsigned long long)base, (unsigned long long)qcom_mdt_span(&image), (long long)a.x0,
                  (unsigned long long)a.x1);
            if (!a.fine()) return Place;
        }
        // All of the place is written: what a firmware before left there is no business of this one.
        uint8_t *piece = b.work();
        constexpr uint32_t whole = 65536;
        volatile uint8_t *to = b.at(Board::VideoRam);
        __builtin_memset(piece, 0, whole);
        for (uint64_t done = 0; done < room; done += whole) put(to + done, piece, whole);
        for (unsigned s = 0; s < image.count; ++s) {
            const auto &g = image.segment[s];
            uint64_t at = 0;
            if (!g.load) continue;
            if (qcom_mdt_place(&image, s, base, room, &at)) return Room;
            for (uint64_t done = 0; done < g.file_size;) {
                const uint64_t left = g.file_size - done;
                const uint32_t take = uint32_t(left < whole ? left : whole);
                if (b.read(g.file_offset + done, piece, take)) return File;
                put(to + at + done, piece, take);
                done += take;
            }
        }
        return Fine;
    }
    // The firmware's own table, the start, and the three parts of the unit's addresses.
    unsigned go()
    {
        if (!firmware) {
            firmware = new (static_cast<void *>(ownPlace)) Stream(registers, reinterpret_cast<volatile uint64_t *>(own.data), own.at, firmwarePages);
            if (firmware->map(0, b.address(Board::VideoRam), b.bytes(Board::VideoRam), Stream::Plain, true, true)) { firmware = nullptr; return FirmwareStream; }
        }
        if (!firmware->bank) {
            b.alone(true);
            unsigned why = firmware->open();
            if (!why) why = firmware->route(firmwareStream, 0);
            if (why) firmware->close();
            b.alone(false);
            b.say("video firmware: stream %#x, bank %u, number %u: %u\n", firmwareStream, firmware->bank, firmware->tag, why);
            if (why) return FirmwareStream;
        }
        auto a = b.call(QCOM_SCM_SVC_PIL << 8 | QCOM_SCM_PAS_AUTH_AND_RESET, qcom_scm_args(1, 0, 0, 0), number);
        b.say("video firmware: start x0=%lld x1=%llu\n", (long long)a.x0, (unsigned long long)a.x1);
        if (!a.fine()) return Start;
        static constexpr uint64_t parts[3][3] = {{0, 0, 0x1000000}, {1, 0x1000000, 0x24800000}, {5, 0x25800000, 0xda600000}};
        for (const auto &p : parts) {
            a = b.call(0xc08, qcom_scm_args(4, 0, 0, 0), p[0], 0, p[1], p[2]);
            // Without them the firmware says so itself as it starts (Region).
            if (a.x0 || a.x1) b.say("video addresses: part %llu x0=%lld x1=%llu\n", (unsigned long long)p[0], (long long)a.x0, (unsigned long long)a.x1);
        }
        return Fine;
    }
    // iris_vpu_boot_firmware. AT: where the unit finds the queues, BYTES of them in whole MiB, and REASON the place for its last words.
    unsigned boot(uint32_t at, uint32_t bytes, uint32_t reason)
    {
        const auto v = Board::Video;
        b.set(v, 0xa0064, at);
        b.set(v, 0xa0068, bytes);
        b.set(v, 0xa0054, at);
        b.set(v, 0xa0050, 1);
        b.set(v, 0xa005c, reason);
        b.set(v, 0xa0058, 0);                                           // one user of the unit; the X1 has 1 here, which this firmware takes for two
        b.set(v, 0xa0048, 1);
        status = 0;
        for (unsigned i = 0; i < 2000 && !(status = b.get(v, 0xa004c)); ++i) b.pause(100);
        if (status & 0xfe || !(status & 1)) {
            b.say("video firmware: status %#x, power %#x, processor %#x\n", status, b.get(v, 0xb0080), b.get(v, 0xc0010));
            faults();
            return status & 0xfe ? Region : Silent;
        }
        b.set(v, 0xa0148, 1);
        b.set(v, 0xa0168, 0);
        return Fine;
    }
    bool faults()
    {
        uint64_t far = 0;
        bool any = false;
        if (firmware) if (const uint32_t f = firmware->fault(far)) { b.say("video firmware reached for %#llx: %#x\n", (unsigned long long)far, f); firmware->forgive(); any = true; }
        if (table) if (const uint32_t f = table->stream.fault(far)) { b.say("video unit reached for %#llx: %#x\n", (unsigned long long)far, f); table->stream.forgive(); any = true; }
        if (pictures) if (const uint32_t f = pictures->stream.fault(far)) { b.say("video unit reached for a picture at %#llx: %#x\n", (unsigned long long)far, f); pictures->stream.forgive(); any = true; }
        return any;
    }
    // The clocks still run. Afterwards the unit reaches nothing.
    void stop()
    {
        if (loaded) {
            const auto a = b.call(QCOM_SCM_SVC_PIL << 8 | QCOM_SCM_PAS_SHUTDOWN, qcom_scm_args(1, 0, 0, 0), number);
            b.say("video firmware: stop x0=%lld x1=%llu\n", (long long)a.x0, (unsigned long long)a.x1);
            loaded = !a.fine();
        }
        b.alone(true);
        if (firmware) firmware->close();
        if (table) table->stream.close();
        if (pictures) pictures->stream.close();
        b.alone(false);
        open = false;
    }
};
} // namespace surface9
